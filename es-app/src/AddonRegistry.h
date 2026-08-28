#pragma once
#ifndef ES_APP_ADDON_REGISTRY_H
#define ES_APP_ADDON_REGISTRY_H

#include <string>
#include <vector>

// One installed addon, as described by its addon.json manifest.
struct AddonEntry
{
	std::string name;     // short identifier, used when logging about this addon
	std::string title;    // what the user sees in the menu
	std::string execPath; // absolute path of the program to spawn
	std::string workDir;  // absolute path of the addon's own directory (the child's cwd)
};

// Addons live in ~/.emulationstation/addons/<name>/addon.json - see ADDONS.md.
// Nothing is cached: entriesFor() rescans the directory every time it is called, which
// happens when a menu is built, so installing an addon only costs a trip to the menu.
namespace AddonRegistry
{
	std::string getAddonsPath();

	// Every "menu" addon that asked to be mounted at the given mount point, sorted by title.
	// An addon with a type or a mount point this version of ES does not know about is skipped
	// without complaint - it belongs to a newer ES.
	std::vector<AddonEntry> entriesFor(const std::string& mount);
}

#endif // ES_APP_ADDON_REGISTRY_H
