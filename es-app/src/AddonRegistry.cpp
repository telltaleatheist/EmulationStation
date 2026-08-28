#include "AddonRegistry.h"

#include "utils/FileSystemUtil.h"
#include "Log.h"

#include <rapidjson/document.h>
#include <rapidjson/error/en.h>

#include <algorithm>
#include <fstream>
#include <sstream>

using namespace rapidjson;

namespace
{
	std::string getString(const Value& v, const char* key, const std::string& def = "")
	{
		if(!v.HasMember(key) || !v[key].IsString())
			return def;

		return v[key].GetString();
	}

	// Reads <dir>/addon.json.  Returns false - quietly - for a directory that is not an addon
	// at all, and after a warning for one whose manifest we cannot make sense of.
	bool readManifest(const std::string& dir, AddonEntry& entryOut, std::string& mountOut)
	{
		const std::string manifestPath = dir + "/addon.json";

		std::ifstream stream(manifestPath.c_str());
		if(!stream.good())
			return false;

		std::stringstream contents;
		contents << stream.rdbuf();

		Document doc;
		doc.Parse(contents.str().c_str());

		if(doc.HasParseError())
		{
			LOG(LogWarning) << "Could not parse addon manifest " << manifestPath << ":\n\t" << GetParseError_En(doc.GetParseError());
			return false;
		}

		if(!doc.IsObject())
		{
			LOG(LogWarning) << "Addon manifest " << manifestPath << " is not a JSON object - skipping this addon";
			return false;
		}

		// an addon type this version of ES does not implement: not our business, and not an error
		if(getString(doc, "type") != "menu")
			return false;

		const std::string exec = getString(doc, "exec");
		if(exec.empty())
		{
			LOG(LogWarning) << "Addon manifest " << manifestPath << " has no \"exec\" - skipping this addon";
			return false;
		}

		entryOut.name = getString(doc, "name", Utils::FileSystem::getFileName(dir));
		entryOut.title = getString(doc, "title", entryOut.name);
		entryOut.workDir = dir;
		entryOut.execPath = Utils::FileSystem::isAbsolute(exec)
			? Utils::FileSystem::getGenericPath(exec)
			: Utils::FileSystem::getGenericPath(dir + "/" + exec);

		if(!Utils::FileSystem::isRegularFile(entryOut.execPath))
		{
			LOG(LogWarning) << "Addon \"" << entryOut.name << "\" points at " << entryOut.execPath << ", which does not exist - skipping this addon";
			return false;
		}

		mountOut = getString(doc, "mount");
		return true;
	}
}

std::string AddonRegistry::getAddonsPath()
{
	return Utils::FileSystem::getGenericPath(Utils::FileSystem::getHomePath() + "/.emulationstation/addons");
}

std::vector<AddonEntry> AddonRegistry::entriesFor(const std::string& mount)
{
	std::vector<AddonEntry> entries;

	const std::string addonsPath = getAddonsPath();

	// no addons directory is the normal case - ES behaves exactly as it always has
	if(!Utils::FileSystem::isDirectory(addonsPath))
		return entries;

	const Utils::FileSystem::stringList dirContent = Utils::FileSystem::getDirContent(addonsPath);
	for(auto it = dirContent.cbegin(); it != dirContent.cend(); it++)
	{
		if(!Utils::FileSystem::isDirectory(*it))
			continue;

		AddonEntry entry;
		std::string entryMount;

		if(!readManifest(*it, entry, entryMount))
			continue;

		if(entryMount != mount)
			continue;

		entries.push_back(entry);
	}

	// getDirContent() hands them over in whatever order the filesystem felt like, so sort
	// for a menu that does not rearrange itself between boots
	std::sort(entries.begin(), entries.end(), [](const AddonEntry& a, const AddonEntry& b) { return a.title < b.title; });

	return entries;
}
