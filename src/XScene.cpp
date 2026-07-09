#include "XScene.h"
#include "AssetLoader.h"
#include "Director.h"
#include "Notifier.h"

XScene::XScene(unique_ptr<XGUI::GUILoader> Loader, unique_ptr<XGUI::GUI> G) :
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
	if (GUI)
		GUI->HandleInput(Input);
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
				}
			}
			catch (const XGUI::error& e)
			{
				Notif::ToastError("Failed to reload. Check logs");
			}
		}
		GUI->Update(Args);
	}
}

void XScene::Render(const Renderer& Renderer) const
{
	if (GUI)
		GUI->Render(Renderer);

	auto& Debug = Director::Only().GetDebug();
	if (Debug.bShowRenderingStats)
	{
		string str = format("Num widgets: {}", Debug.NumWidgetsThatExist);
		Renderer.DrawText(
			str,
			5, 60,
			{ 255, 255, 0, 255 }
		);
	}
}
