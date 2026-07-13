#pragma once

#include "GUILoader.h"
#include "Scene.h"
#include "PlayerController.h"
#include "IGameState.h"
#include "UpdateDelayTicker.h"

class XScene : public Scene, public PlayerController, public IGameState
{
public:
	XScene(unique_ptr<XGUI::GUILoader> Loader, unique_ptr<XGUI::GUI> G);

	/// <summary>
	/// Called once the scene is created and loaded
	/// immediately before the first render. Only called once per
	/// instantiation (exiting and re-entering the scene will re-trigger)
	/// </summary>
	void EnterScene(sol::table Props);

	void HandleInput(const Input& Input) override;
	void Update(const TickArgs& Args) override;
	void Render(const Renderer& Renderer) const override;

private:
	bool bIsErrored;
	unique_ptr<XGUI::GUILoader> Loader;
	unique_ptr<XGUI::GUI> GUI;
	UpdateDelayTicker Ticker;
};

