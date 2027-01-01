#pragma once
#include <map>
#include <set>

class EditorComponent;

class PrefabLibraryWindow : public wi::gui::Window
{
public:
	using Entity = wi::ecs::Entity;
	struct Asset
	{
		std::string base, category, tags, components;
		std::set<std::string> references;
		bool favorite = false;
		int64_t stamp = 0;
	};
	struct Rows : wi::gui::TreeList
	{
		int Hovered() const { return item_highlight; }
	};
	EditorComponent* editor = nullptr;
	std::map<std::string, Asset> assets;
	std::vector<std::string> paths;
	std::string folder, current, pinned, filter;
	std::shared_ptr<wi::scene::Scene> model, clipboard;
	Entity copiedRoot = 0, instance = 0;
	uint64_t tab = 0;
	std::string copiedField;
	std::vector<std::string> fields;
	float yaw = 0, zoom = 1;
	bool dirty = false, overrides = false;
	Rows tree, details;
	wi::gui::TextInputField search, category, tags;
	wi::gui::ComboBox categories;
	wi::gui::Button favorite, favorites, browse, refresh, preview, reset, open, base, place;
	wi::gui::Button references, pin, compare, rebase, independent, recover;
	wi::gui::Button apply, revert, promote, copy, paste, all, library;
	wi::gui::Label title, stats, status, categoryLabel, tagsLabel;
	bool onlyFavorites = false;
	void Create(EditorComponent* owner);
	void ResizeLayout() override;
	void Update(const wi::Canvas& canvas, float dt) override;
	void Show(const std::string& file = "", Entity root = 0, bool inspect = false);
	void Scan();
	void Filter();
	void SelectFile(const std::string& file);
	void ShowDetails();
	void SaveMetadata();
	std::vector<std::string> References(const std::string& file) const;
	bool Rewrite(const std::string& file, const std::string& parent);
	bool Transfer(Entity root, const std::string& field, bool copying);
	bool ApplyBase(Entity root, const std::string& field);
	void Recover(Entity root);
	void Action(const std::string& command);
};
