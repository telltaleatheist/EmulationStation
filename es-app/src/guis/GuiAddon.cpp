#include "guis/GuiAddon.h"

#include "components/TextComponent.h"
#include "guis/GuiMsgBox.h"
#include "guis/GuiTextEditPopup.h"
#include "utils/StringUtil.h"
#include "views/ViewController.h"
#include "Log.h"
#include "SystemData.h"
#include "Window.h"

#include <rapidjson/document.h>
#include <rapidjson/error/en.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

// how long an addon may stay silent after being spawned before we say something ourselves
#define ADDON_STARTUP_GRACE_MS 10000

typedef rapidjson::Writer<rapidjson::StringBuffer> JsonWriter;

namespace
{
	std::string getString(const rapidjson::Value& v, const char* key, const std::string& def = "")
	{
		if(!v.HasMember(key) || !v[key].IsString())
			return def;

		return v[key].GetString();
	}

	void writeKey(JsonWriter& writer, const std::string& key)
	{
		writer.Key(key.c_str(), (rapidjson::SizeType)key.size());
	}

	void writeString(JsonWriter& writer, const std::string& value)
	{
		writer.String(value.c_str(), (rapidjson::SizeType)value.size());
	}

	// GuiMsgBox has no title of its own, so the addon's title becomes the first line.
	std::string boxText(const std::string& title, const std::string& text)
	{
		if(title.empty())
			return text;

		if(text.empty())
			return Utils::String::toUpper(title);

		return Utils::String::toUpper(title) + "\n" + text;
	}
}

GuiAddon::GuiAddon(Window* window, const AddonEntry& addon) : GuiComponent(window),
	mAddon(addon), mScreen(SCREEN_NONE), mPending(PENDING_NONE), mClosing(false), mStartFailed(false),
	mSilentTime(0)
{
	setSize((float)Renderer::getScreenWidth(), (float)Renderer::getScreenHeight());

	if(!mProcess.start(mAddon.execPath, mAddon.workDir))
	{
		// we cannot delete ourselves before we exist, so the first update() reports it
		mStartFailed = true;
		return;
	}

	sendEvent("start");
}

GuiAddon::~GuiAddon()
{
	mProcess.terminate();
}

bool GuiAddon::input(InputConfig* config, Input input)
{
	// the addon decides what "back" means, so it only ever hears about it
	if(config->isMappedTo("b", input) && input.value != 0)
	{
		sendEvent("back");
		return true;
	}

	// the way out of an addon that has stopped answering
	if(config->isMappedTo("start", input) && input.value != 0)
	{
		LOG(LogInfo) << "Closing addon \"" << mAddon.name << "\" at the user's request";
		closeAddon("");
		return true;
	}

	return GuiComponent::input(config, input);
}

void GuiAddon::update(int deltaTime)
{
	GuiComponent::update(deltaTime);

	if(mStartFailed)
	{
		closeAddon("COULD NOT START ADDON\n" + mAddon.title);
		return;
	}

	// a modal we pushed is gone without having answered, so the user backed out of it
	if(mPending != PENDING_NONE)
	{
		mPending = PENDING_NONE;
		sendEvent("back");
	}

	std::vector<std::string> lines;
	const bool alive = mProcess.poll(lines);

	for(auto it = lines.cbegin(); it != lines.cend(); it++)
		mLines.push_back(*it);

	// stop as soon as a command puts a modal up: the rest waits until it is answered
	while(!mClosing && (mPending == PENDING_NONE) && !mLines.empty())
	{
		const std::string line = mLines.front();
		mLines.pop_front();
		handleLine(line);
	}

	if(mClosing)
	{
		closeAddon("");
		return;
	}

	// a modal that is still up holds callbacks that point at us, so an addon that died
	// mid-question is only cleaned up once the question has been answered
	if(!alive && (mPending == PENDING_NONE))
	{
		if(mProcess.exitedCleanly())
			closeAddon("");
		else
			closeAddon("ADDON EXITED UNEXPECTEDLY\n" + mAddon.title);

		return;
	}

	// never leave the user looking at nothing because an addon is slow to wake up
	if((mScreen == SCREEN_NONE) && (mPending == PENDING_NONE))
	{
		mSilentTime += deltaTime;

		if(mSilentTime >= ADDON_STARTUP_GRACE_MS)
			showProgress("PLEASE WAIT", "Starting " + mAddon.title + "...");
	}
}

void GuiAddon::onSizeChanged()
{
	if((mScreen != SCREEN_PROGRESS) || !mBackground || !mGrid || !mTitle || !mText)
		return;

	mBackground->fitTo(mSize, Vector3f::Zero(), Vector2f(-32, -32));

	mGrid->setRowHeightPerc(0, mTitle->getFont()->getLetterHeight() * 1.9725f / mSize.y(), false);
	mGrid->setRowHeightPerc(1, mText->getFont()->getHeight() * 1.75f / mSize.y(), false);
	mGrid->setSize(mSize);
}

void GuiAddon::handleLine(const std::string& line)
{
	rapidjson::Document doc;
	doc.Parse(line.c_str());

	if(doc.HasParseError())
	{
		LOG(LogWarning) << "Addon \"" << mAddon.name << "\" wrote a line that is not JSON:\n\t" << rapidjson::GetParseError_En(doc.GetParseError());
		return;
	}

	if(!doc.IsObject())
	{
		LOG(LogWarning) << "Addon \"" << mAddon.name << "\" wrote JSON that is not an object - ignoring it";
		return;
	}

	const std::string cmd = getString(doc, "cmd");

	if(cmd == "list")
	{
		std::vector<ListItem> items;

		if(doc.HasMember("items") && doc["items"].IsArray())
		{
			const rapidjson::Value& array = doc["items"];

			for(rapidjson::SizeType i = 0; i < array.Size(); i++)
			{
				if(!array[i].IsObject())
					continue;

				ListItem item;
				item.id = getString(array[i], "id");
				item.label = getString(array[i], "label", item.id);
				item.detail = getString(array[i], "detail");

				if(item.id.empty() && item.label.empty())
					continue;

				items.push_back(item);
			}
		}

		showList(getString(doc, "title", mAddon.title), items);
	}
	else if(cmd == "progress")
	{
		showProgress(getString(doc, "title", mAddon.title), getString(doc, "text"));
	}
	else if(cmd == "message")
	{
		showMessage(getString(doc, "title"), getString(doc, "text"));
	}
	else if(cmd == "confirm")
	{
		showConfirm(getString(doc, "title"), getString(doc, "text"));
	}
	else if(cmd == "input")
	{
		showInput(getString(doc, "title", mAddon.title), getString(doc, "text"), getString(doc, "value"));
	}
	else if(cmd == "close")
	{
		mClosing = true;
	}
	else
	{
		LOG(LogWarning) << "Addon \"" << mAddon.name << "\" sent the unknown command \"" << cmd << "\" - ignoring it";
	}
}

void GuiAddon::showList(const std::string& title, const std::vector<ListItem>& items)
{
	clearScreen();

	mMenu = std::make_shared<MenuComponent>(mWindow, title.c_str());

	std::shared_ptr<Font> font = Font::get(FONT_SIZE_MEDIUM);
	std::shared_ptr<Font> detailFont = Font::get(FONT_SIZE_SMALL);

	for(auto it = items.cbegin(); it != items.cend(); it++)
	{
		ComponentListRow row;
		row.addElement(std::make_shared<TextComponent>(mWindow, it->label, font, 0x777777FF), true);

		if(!it->detail.empty())
			row.addElement(std::make_shared<TextComponent>(mWindow, it->detail, detailFont, 0x888888FF, ALIGN_RIGHT), false);

		const std::string id = it->id;
		row.makeAcceptInputHandler([this, id] { sendEventString("select", "id", id); });

		mMenu->addRow(row);
	}

	// the same BACK button every ES menu wears; it means whatever the addon
	// decides "back" means, exactly as the B button does
	mMenu->addButton("BACK", "back", [this] { sendEvent("back"); });

	mScreen = SCREEN_LIST;
	addChild(mMenu.get());

	setSize(mMenu->getSize());
	setPosition((Renderer::getScreenWidth() - mSize.x()) / 2, Renderer::getScreenHeight() * 0.15f);

	updateHelpPrompts();
}

void GuiAddon::showProgress(const std::string& title, const std::string& text)
{
	// a second progress command just rewrites the screen that is already up
	if((mScreen == SCREEN_PROGRESS) && mTitle && mText)
	{
		mTitle->setText(Utils::String::toUpper(title));
		mText->setText(text);
		return;
	}

	clearScreen();

	mBackground = std::make_shared<NinePatchComponent>(mWindow, ":/frame.png");
	mGrid = std::make_shared<ComponentGrid>(mWindow, Vector2i(1, 3));

	mTitle = std::make_shared<TextComponent>(mWindow, Utils::String::toUpper(title), Font::get(FONT_SIZE_LARGE), 0x555555FF, ALIGN_CENTER);
	mGrid->setEntry(mTitle, Vector2i(0, 0), false, true);

	mText = std::make_shared<TextComponent>(mWindow, text, Font::get(FONT_SIZE_MEDIUM), 0x777777FF, ALIGN_CENTER);
	mGrid->setEntry(mText, Vector2i(0, 1), false, true);

	mBusy = std::make_shared<BusyComponent>(mWindow);
	mGrid->setEntry(mBusy, Vector2i(0, 2), false, true);

	mScreen = SCREEN_PROGRESS;
	addChild(mBackground.get());
	addChild(mGrid.get());

	setSize(Renderer::getScreenWidth() * 0.6f, Renderer::getScreenHeight() * 0.4f);
	setPosition((Renderer::getScreenWidth() - mSize.x()) / 2, (Renderer::getScreenHeight() - mSize.y()) / 2);

	updateHelpPrompts();
}

void GuiAddon::showMessage(const std::string& title, const std::string& text)
{
	mPending = PENDING_CONFIRM;

	mWindow->pushGui(new GuiMsgBox(mWindow, boxText(title, text), "OK",
		[this] { mPending = PENDING_NONE; sendEventBool("confirm", "value", true); }));
}

void GuiAddon::showConfirm(const std::string& title, const std::string& text)
{
	mPending = PENDING_CONFIRM;

	mWindow->pushGui(new GuiMsgBox(mWindow, boxText(title, text),
		"YES", [this] { mPending = PENDING_NONE; sendEventBool("confirm", "value", true); },
		"NO", [this] { mPending = PENDING_NONE; sendEventBool("confirm", "value", false); }));
}

void GuiAddon::showInput(const std::string& title, const std::string& text, const std::string& value)
{
	// GuiTextEditPopup has room for a title and nothing else, so "text" only reaches the log
	if(!text.empty())
		LOG(LogDebug) << "Addon \"" << mAddon.name << "\" asked for input: " << text;

	mPending = PENDING_TEXT;

	mWindow->pushGui(new GuiTextEditPopup(mWindow, title, value,
		[this](const std::string& newValue) { mPending = PENDING_NONE; sendEventString("text", "value", newValue); }, false));
}

void GuiAddon::clearScreen()
{
	if(mMenu)
	{
		removeChild(mMenu.get());
		mMenu.reset();
	}

	if(mGrid)
	{
		removeChild(mGrid.get());
		mGrid.reset();
	}

	if(mBackground)
	{
		removeChild(mBackground.get());
		mBackground.reset();
	}

	mTitle.reset();
	mText.reset();
	mBusy.reset();

	mScreen = SCREEN_NONE;
}

void GuiAddon::sendEvent(const std::string& event)
{
	rapidjson::StringBuffer buffer;
	JsonWriter writer(buffer);

	writer.StartObject();
	writeKey(writer, "event");
	writeString(writer, event);
	writer.EndObject();

	mProcess.send(buffer.GetString());
}

void GuiAddon::sendEventString(const std::string& event, const std::string& key, const std::string& value)
{
	rapidjson::StringBuffer buffer;
	JsonWriter writer(buffer);

	writer.StartObject();
	writeKey(writer, "event");
	writeString(writer, event);
	writeKey(writer, key);
	writeString(writer, value);
	writer.EndObject();

	mProcess.send(buffer.GetString());
}

void GuiAddon::sendEventBool(const std::string& event, const std::string& key, bool value)
{
	rapidjson::StringBuffer buffer;
	JsonWriter writer(buffer);

	writer.StartObject();
	writeKey(writer, "event");
	writeString(writer, event);
	writeKey(writer, key);
	writer.Bool(value);
	writer.EndObject();

	mProcess.send(buffer.GetString());
}

void GuiAddon::closeAddon(const std::string& errorText)
{
	Window* window = mWindow;
	const std::string message = errorText;

	mProcess.terminate();
	delete this;

	if(!message.empty())
		window->pushGui(new GuiMsgBox(window, message, "OK", nullptr));
}

HelpStyle GuiAddon::getHelpStyle()
{
	HelpStyle style = HelpStyle();
	style.applyTheme(ViewController::get()->getState().getSystem()->getTheme(), "system");
	return style;
}

std::vector<HelpPrompt> GuiAddon::getHelpPrompts()
{
	std::vector<HelpPrompt> prompts;

	if((mScreen == SCREEN_LIST) && mMenu)
		prompts = mMenu->getHelpPrompts();

	prompts.push_back(HelpPrompt("b", "back"));
	prompts.push_back(HelpPrompt("start", "close"));

	return prompts;
}
