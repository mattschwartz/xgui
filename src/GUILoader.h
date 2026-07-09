#pragma once

#include <sol/sol.hpp>
#include <set>
#include <filesystem>
#include "XGUI.h"

namespace XGUI
{
	struct FElementTracker
	{
		string RootFilepath;
		filesystem::file_time_type LastWriteTime;
		sol::table SeedData;
		string ScopePrefix;
		weak_ptr<Element> Root;
	};

	/// <summary>
	/// Loads a GUI from XML
	/// </summary>
	class GUILoader
	{

	public:
		GUILoader(const string& Filepath) : Filepath(Filepath) {}

		// parses the given filepath (expected to be xml) and return a
		// fully built GUI.
		unique_ptr<GUI> CreateGUI(const sol::table& Props) const;

		vector<string> StaleFilepaths() const;
		void Reload(GUI& G, const vector<string>& FilepathsToReload);

	private:
		const string Filepath;

		/// <summary>
		/// for iterating and testing if a filepath changed
		/// </summary>
		set<string> Filepaths;
		/// <summary>
		/// stores last write time and other data to reconstruct an element
		/// </summary>
		unordered_map<string, unique_ptr<FElementTracker>> FileWatchers;

		void LoadView(shared_ptr<Element> RootElement, const string Filepath, sol::table SeedData, const string ScopePrefix) const;
		shared_ptr<Element> LoadComponent(Element* Parent, const string& Filepath, const string DataIndex, const string Id, const string ScopePrefix) const;
		shared_ptr<Element> AddChildElement(Element* Parent, pugi::xml_node Node, const string IdOverride, const string& ScopePrefix) const;

		shared_ptr<Element> GetPanel(Element* Parent, pugi::xml_node& Node, const string& IdOverride, const string& ScopePrefix) const;
		shared_ptr<Element> GetText(Element* Parent, pugi::xml_node& Node, const string& IdOverride, const string& ScopePrefix) const;
		shared_ptr<Element> AddGridLayout(Element* Parent, pugi::xml_node& Node, const string& ScopePrefix) const;

		void RecalculatePaintOrder(GUI& G) const;
	};

	/// <summary>
	/// An XML-defined Event. Values cannot be parameterized
	/// </summary>
	class XEvent
	{
	public:
		XEvent(pugi::xml_node Node) : Node(Node) {}

		string Name() const { return Node.attribute("name").value(); }
		string Handler() const { return Node.attribute("handler").value(); }

	private:
		pugi::xml_node Node;
	};

	/// <summary>
	/// An XML-defined GridLayout. Cannot be parameterized
	/// </summary>
	class XGridLayout
	{
	public:
		XGridLayout(pugi::xml_node Node) : Node(Node) {}

		int Columns() const { return Node.attribute("columns").as_int(); }
		int Rows() const { return Node.attribute("rows").as_int(); }
		Dim CellSize() const;
		string DataCollection() const { return Node.attribute("dataCollection").value(); }
		pair<int, int> Gutter() const;

	private:
		pugi::xml_node Node;
	};

	/// <summary>
	/// An XML-defined widget
	/// </summary>
	class XWidget
	{
	public:
		XWidget(pugi::xml_node Node) : Node(Node) {}

		shared_ptr<Element> GetElement(const string& IdOverride, const string& ScopePrefix) const;

	private:
		pugi::xml_node Node;

		string Id() const { return Node.attribute("id").value(); }
		string Texture(const string& ScopePrefix) const;
		string BackgroundColor(const string& ScopePrefix) const;
		string BorderColor(const string& ScopePrefix) const;
		string Color(const string& ScopePrefix) const;
		string BorderSize(const string& ScopePrefix) const;
		string Visible(const string& ScopePrefix) const;
		int Layer() const;

		string Text(const string& ScopePrefix) const;
		string FontSize(const string& ScopePrefix) const;
		string Wrap(const string& ScopePrefix) const;

		string Position(const string& ScopePrefix) const;
		string Size(const string& ScopePrefix) const;
		string TextAlign(const string& ScopePrefix) const;

		/// <summary>
		/// true if the Element acts as a modal
		/// </summary>
		/// <returns></returns>
		bool Modal() const;

		std::optional<string> OnMouseMoved() const;
		std::optional<string> OnMouseEntered() const;
		std::optional<string> OnMouseExited() const;
		std::optional<string> OnMouseClicked() const;
		std::optional<string> OnKeyPressed() const;
		std::optional<string> OnFocus() const;
		std::optional<string> OnBlur() const;
	};
}

