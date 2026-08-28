#pragma once
#ifndef ES_APP_GUIS_GUI_ADDON_H
#define ES_APP_GUIS_GUI_ADDON_H

#include "components/BusyComponent.h"
#include "components/ComponentGrid.h"
#include "components/MenuComponent.h"
#include "components/NinePatchComponent.h"
#include "AddonProcess.h"
#include "AddonRegistry.h"
#include "GuiComponent.h"

#include <deque>

class TextComponent;

// Hosts an addon: spawns it headless, then draws whichever screen it asks for out of ES's
// own components.  The addon owns the navigation - "b" is reported to it instead of closing
// anything - so all this class ever does is react to lines arriving on the pipe.  The
// protocol is documented in ADDONS.md.
class GuiAddon : public GuiComponent
{
public:
	GuiAddon(Window* window, const AddonEntry& addon);
	virtual ~GuiAddon();

	bool input(InputConfig* config, Input input) override;
	void update(int deltaTime) override;
	void onSizeChanged() override;
	std::vector<HelpPrompt> getHelpPrompts() override;
	HelpStyle getHelpStyle() override;

private:
	enum Screen
	{
		SCREEN_NONE,
		SCREEN_LIST,
		SCREEN_PROGRESS
	};

	// A modal we pushed on top of ourselves and are waiting on.  While one is up we are not
	// the top of the GUI stack, so update() - and with it the pipe - is not running.
	enum Pending
	{
		PENDING_NONE,
		PENDING_CONFIRM,
		PENDING_TEXT
	};

	struct ListItem
	{
		std::string id;
		std::string label;
		std::string detail;
	};

	void handleLine(const std::string& line);

	void showList(const std::string& title, const std::vector<ListItem>& items);
	void showProgress(const std::string& title, const std::string& text);
	void showMessage(const std::string& title, const std::string& text);
	void showConfirm(const std::string& title, const std::string& text);
	void showInput(const std::string& title, const std::string& text, const std::string& value);
	void clearScreen();

	void sendEvent(const std::string& event);
	void sendEventString(const std::string& event, const std::string& key, const std::string& value);
	void sendEventBool(const std::string& event, const std::string& key, bool value);

	// deletes this - return as soon as it comes back
	void closeAddon(const std::string& errorText);

	AddonEntry mAddon;
	AddonProcess mProcess;
	std::deque<std::string> mLines; // received from the addon, not handled yet

	Screen mScreen;
	Pending mPending;
	bool mClosing;
	bool mStartFailed;
	int mSilentTime; // ms since the spawn without the addon having put anything on screen

	std::shared_ptr<MenuComponent> mMenu;            // SCREEN_LIST
	std::shared_ptr<NinePatchComponent> mBackground; // SCREEN_PROGRESS
	std::shared_ptr<ComponentGrid> mGrid;            // SCREEN_PROGRESS
	std::shared_ptr<TextComponent> mTitle;           // SCREEN_PROGRESS
	std::shared_ptr<TextComponent> mText;            // SCREEN_PROGRESS
	std::shared_ptr<BusyComponent> mBusy;            // SCREEN_PROGRESS
};

#endif // ES_APP_GUIS_GUI_ADDON_H
