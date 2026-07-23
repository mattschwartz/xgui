#include "XScene.h"
#include "AssetLoader.h"
#include "Director.h"
#include "Notifier.h"
#include "LuaLoader.h"

XScene::XScene(unique_ptr<XGUI::GUILoader> Loader, unique_ptr<XGUI::GUI> G) :
	bIsErrored(false),
	Loader(move(Loader)),
	GUI(move(G)),
	Ticker(200)
{
}

void XScene::EnterScene(sol::table Props)
{
	// no re-entry without unloading first
	if (!GUI)
		GUI = Loader->CreateGUI(Props);
}

void XScene::HandleInput(const Input& Input)
{
	if (GUI && !bIsErrored)
	{
		try
		{
			GUI->HandleInput(Input);
		}
		catch (const XGUI::error& e)
		{
			SDL_LogError(0, "Failed to handle input: %s", e.what());
			Notif::ToastError("Failed to handle input. Check logs");
			bIsErrored = true;
		}
	}
	if (bIsErrored)
	{
		if (Input.IsBindingDown(B_UI_BACK))
		{
			// go ahead and clear the GUI since the user can't do anything else
			SceneManager::Only().TearDownScene();
		}
	}
}

void XScene::Update(const TickArgs& Args)
{
	if (GUI)
	{
		if (Ticker.IsDurationPassed())
		{
			Ticker.Reset();
			try
			{
				vector<string> StaleFilepaths = Loader->StaleFilepaths();
				if (!StaleFilepaths.empty())
				{
					Loader->Reload(*GUI, StaleFilepaths);
					SDL_Log("Reloaded");
				}
			}
			catch (const XGUI::error& e)
			{
				SDL_LogError(0, "Failed to reload: %s", e.what());
				Notif::ToastError("Failed to reload. Check logs");
				bIsErrored = true;
			}
			catch (const sol::error& e)
			{
				SDL_LogError(0, "Failed to reload: %s", e.what());
				Notif::ToastError("Failed to reload. Check logs");
				bIsErrored = true;
			}
			catch (...) {
				SDL_LogError(0, "Failed and I don't know why");
				Notif::ToastError("Fatal unknown error. Check logs");
				bIsErrored = true;
			}
		}

		if (!bIsErrored)
		{
			try
			{
				GUI->Update(Args);
			}
			catch (const XGUI::error& e)
			{
				SDL_LogError(0, "Failed to update: %s", e.what());
				Notif::ToastError("Failed to update. Check logs");
				bIsErrored = true;
			}
		}
	}
}

void XScene::Render(const Renderer& Renderer) const
{
	if (GUI && !bIsErrored)
		GUI->Render(Renderer);

	if (bIsErrored)
	{
		Renderer.DrawText("Fatal error in script. Press Escape to close and check logs.", 200, 200, { 255, 0, 0, 255 });
	}

	auto& Debug = Director::Only().GetDebug();
	if (Debug.bShowRenderingStats)
	{
		string str = format("Num widgets: {}", Debug.NumWidgetsThatExist);
		Renderer.DrawText(
			str,
			5, 60,
			{ 255, 255, 0, 255 }
		);
		Renderer.DrawText(
			format("Lua Heap (kB): {}", Debug.LuaHeapSizeKb),
			5, 80,
			{ 255, 255, 0, 255 }
		);
	}
}
