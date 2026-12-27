#include "stdafx.h"
#include "Editor.h"
#include "json.hpp"
#include <array>
#include <filesystem>
#include <random>
#include <set>

using namespace wi::ecs;
using namespace wi::scene;

namespace
{
	using Json = nlohmann::json;
	using Action = EditorComponent::PrefabAction;
	using Watch = EditorComponent::PrefabWatch;
	namespace fs = std::filesystem;

	std::string Path(const std::string& file)
	{
		if (file.empty())
			return {};
		std::error_code ec;
		auto path = fs::absolute(fs::u8path(file), ec);
		if (ec)
			return {};
		path = fs::weakly_canonical(path, ec);
		if (ec)
			return {};
		const auto bytes = path.generic_u8string();
		return std::string(bytes.begin(), bytes.end());
	}

	int64_t Stamp(const std::string& path)
	{
		std::error_code ec;
		auto timestamp = fs::last_write_time(fs::u8path(path), ec);
		return ec ? 0 : timestamp.time_since_epoch().count();
	}

	uint64_t NewKey()
	{
		static thread_local std::mt19937_64 keys(std::random_device{}());
		return keys() | (1ull << 63);
	}

	const PrefabComponent* Link(const Scene& scene, Entity id)
	{
		auto* node = scene.prefabs.GetComponent(id);
		return node && !node->source.empty() ? node : nullptr;
	}

	Entity Parent(const Scene& scene, Entity id)
	{
		auto* parent = scene.hierarchy.GetComponent(id);
		return parent ? parent->parentID : INVALID_ENTITY;
	}

	// A nested instance gets its own key space. Duplicating the same asset in
	// two slots must never make the two sets of descendants share overrides.
	struct Tree
	{
		std::map<std::string, Entity> nodes;
		std::map<Entity, std::string> keys;
		bool valid = true;

		Tree(Scene& scene, Entity root, bool initialize = false)
		{
			std::map<Entity, std::vector<Entity>> children;
			for (size_t i = 0; i < scene.hierarchy.GetCount(); ++i)
				children[scene.hierarchy[i].parentID].push_back(scene.hierarchy.GetEntity(i));

			// Legacy files have no keys. Assign by serialized hierarchy order
			// once, before editing, and persist the keys on the next save.
			const bool legacy = scene.prefabs.GetCount() == 0;
			std::vector<Entity> queue = { root };
			nodes["root"] = root;
			keys[root] = "root";
			if (initialize && !scene.prefabs.Contains(root))
				scene.prefabs.Create(root).key = NewKey();
			for (size_t i = 0; i < queue.size(); ++i)
			{
				const Entity parent = queue[i];
				const auto& parentKey = keys.at(parent);
				std::string prefix = parentKey.substr(0, parentKey.rfind('/') + 1);
				if (parent != root && Link(scene, parent))
					prefix = parentKey + "/";
				for (Entity child : children[parent])
				{
					if (keys.count(child))
					{
						valid = false;
						return;
					}
					if (initialize && !scene.prefabs.Contains(child))
						scene.prefabs.Create(child).key = legacy ? queue.size() : NewKey();
					auto* node = scene.prefabs.GetComponent(child);
					if (!node || !node->key)
					{
						valid = false;
						return;
					}
					std::string key = prefix + std::to_string(node->key);
					if (nodes.count(key))
					{
						if (!initialize)
						{
							valid = false;
							return;
						}
						node->key = NewKey();
						key = prefix + std::to_string(node->key);
					}
					nodes[key] = child;
					keys[child] = key;
					queue.push_back(child);
				}
			}
		}
	};

	Entity AssetRoot(Scene& scene)
	{
		wi::unordered_set<Entity> all;
		scene.FindAllEntities(all);
		Entity root = INVALID_ENTITY;
		for (Entity id : all)
		{
			if (scene.hierarchy.Contains(id))
				continue;
			if (root != INVALID_ENTITY || !scene.transforms.Contains(id))
				return INVALID_ENTITY;
			root = id;
		}
		if (root == INVALID_ENTITY)
			return INVALID_ENTITY;
		Tree tree(scene, root, true);
		return tree.valid && tree.nodes.size() == all.size() ? root : INVALID_ENTITY;
	}

	// Keep the instance placement local to its parent. Rotation is one atomic
	// property, while position and scale are independently editable per axis.
	template<typename Visit>
	void Properties(Scene& scene, Entity id, bool root, Visit visit)
	{
		if (auto* n = scene.names.GetComponent(id))
			visit("Name", n->name);
		if (auto* t = scene.transforms.GetComponent(id); t && !root)
		{
			visit("Position X", t->translation_local.x);
			visit("Position Y", t->translation_local.y);
			visit("Position Z", t->translation_local.z);
			visit("Scale X", t->scale_local.x);
			visit("Scale Y", t->scale_local.y);
			visit("Scale Z", t->scale_local.z);
			auto& q = t->rotation_local;
			std::array<float, 4> rot = { q.x, q.y, q.z, q.w };
			if (visit("Rotation", rot))
				q = XMFLOAT4(rot[0], rot[1], rot[2], rot[3]);
		}
		auto color = [&](const char* name, XMFLOAT4& c) {
			std::array<float, 4> rgba = { c.x, c.y, c.z, c.w };
			if (visit(name, rgba))
				c = XMFLOAT4(rgba[0], rgba[1], rgba[2], rgba[3]);
		};
		if (auto* m = scene.materials.GetComponent(id))
		{
			color("Base color", m->baseColor);
			color("Emission", m->emissiveColor);
			color("Specular", m->specularColor);
			color("Sheen", m->sheenColor);
			visit("Sheen roughness", m->sheenRoughness);
			visit("Clearcoat", m->clearcoat);
			visit("Clearcoat roughness", m->clearcoatRoughness);
			visit("Refraction", m->refraction);
			visit("Saturation", m->saturation);
			visit("Roughness", m->roughness);
			visit("Metalness", m->metalness);
			visit("Reflectance", m->reflectance);
			visit("Transmission", m->transmission);
			visit("Normal strength", m->normalMapStrength);
			visit("Alpha reference", m->alphaRef);
		}
		if (auto* o = scene.objects.GetComponent(id))
		{
			color("Object color", o->color);
			color("Object emission", o->emissiveColor);
			color("Rim highlight", o->rimHighlightColor);
			visit("LOD bias", o->lod_bias);
			visit("Draw distance", o->draw_distance);
			visit("Object alpha reference", o->alphaRef);
		}
		if (auto* l = scene.lights.GetComponent(id))
		{
			visit("Light intensity", l->intensity);
			visit("Light range", l->range);
			visit("Light radius", l->radius);
			visit("Light type", l->type);
			visit("Light length", l->length);
			visit("Light height", l->height);
			visit("Volumetric boost", l->volumetric_boost);
			visit("Outer angle", l->outerConeAngle);
			visit("Inner angle", l->innerConeAngle);
			std::array<float, 3> rgb = { l->color.x, l->color.y, l->color.z };
			if (visit("Light color", rgb))
				l->color = XMFLOAT3(rgb[0], rgb[1], rgb[2]);
		}
		if (auto* l = scene.layers.GetComponent(id))
			visit("Layer mask", l->layerMask);
		if (auto* c = scene.cameras.GetComponent(id))
		{
			visit("Field of view", c->fov);
			visit("Near plane", c->zNearP);
			visit("Far plane", c->zFarP);
			visit("Focal length", c->focal_length);
			visit("Aperture", c->aperture_size);
		}
		if (auto* sound = scene.sounds.GetComponent(id))
			visit("Sound volume", sound->volume);
		if (auto* video = scene.videos.GetComponent(id))
			visit("Video volume", video->volume);
	}

	Json Capture(Scene& scene, const Tree& tree)
	{
		Json result = Json::object();
		for (const auto& [key, id] : tree.nodes)
		{
			auto& fields = result[key];
			fields["@parent"] = key == "root" ? "" : tree.keys.at(Parent(scene, id));
			std::vector<std::string> types;
			for (const auto& entry : scene.componentLibrary.entries)
				if (!(key == "root" && entry.first == "wi::scene::Scene::hierarchy") && entry.second.component_manager->Contains(id))
					types.push_back(entry.first);
			std::sort(types.begin(), types.end());
			fields["@components"] = types;
			Properties(scene, id, key == "root", [&](const char* name, auto& value) {
				fields[name] = value;
				return false;
			});
		}
		return result;
	}

	struct Change
	{
		std::string key, field;
		Json value;
		std::string ID() const { return key + ":" + field; }
	};
	using Changes = std::vector<Change>;

	bool Diff(Scene& scene, const Tree& tree, const std::string& baseline, Changes& changes)
	{
		if (!tree.valid)
			return false;
		const auto old = Json::parse(baseline, nullptr, false);
		if (!old.is_object() || old.size() != tree.nodes.size() + old.count("@revision"))
			return false;
		const auto now = Capture(scene, tree);
		for (const auto& [key, fields] : now.items())
		{
			if (!old.contains(key) || !old[key].is_object() || old[key].size() != fields.size())
				return false;
			for (const auto& [field, value] : fields.items())
			{
				if (!old[key].contains(field))
					return false;
				if (old[key][field] != value)
				{
					if ((!field.empty() && field[0] == '@') || value.is_null())
						return false;
					changes.push_back({ key, field, value });
				}
			}
		}
		return true;
	}

	// Only values captured from live components are written, never untrusted
	// JSON from the file. Missing targets are conflicts, not silent data loss.
	bool Patch(Scene& scene, const Tree& tree, const Changes& changes)
	{
		for (const Change& change : changes)
		{
			auto found = tree.nodes.find(change.key);
			if (found == tree.nodes.end())
				return false;
			Entity id = found->second;
			bool applied = false;
			Properties(scene, id, change.key == "root", [&](const char* name, auto& value) {
				if (name != change.field)
					return false;
				change.value.get_to(value);
				applied = true;
				return true;
			});
			if (!applied)
				return false;
			if (auto* t = scene.transforms.GetComponent(id))
				t->SetDirty();
			if (auto* m = scene.materials.GetComponent(id))
				m->SetDirty();
			if (auto* c = scene.cameras.GetComponent(id))
				c->SetDirty();
		}
		return true;
	}

	// Never destroy a live hierarchy before its complete replacement is ready.
	Entity CopyTree(Scene& from, Entity root, Scene& into, const Tree* existing = nullptr)
	{
		wi::Archive data;
		EntitySerializer writer, reader;
		from.Entity_Serialize(data, writer, root);
		data.SetReadModeAndResetPos(true);
		if (existing)
		{
			Tree incoming(from, root);
			for (const auto& [key, id] : incoming.nodes)
			{
				auto match = existing->nodes.find(key);
				if (match != existing->nodes.end())
					reader.remap[id] = match->second;
			}
		}
		return into.Entity_Serialize(data, reader);
	}

	// Store times only, never machine-specific absolute paths in the snapshot.
	Json Revision(const Watch& watch)
	{
		Json times = Json::array();
		for (const auto& entry : watch.files)
			times.push_back(entry.second);
		return times;
	}

	std::string Snapshot(Scene& scene, const Tree& tree, const Watch& watch)
	{
		Json state = Capture(scene, tree);
		state["@revision"] = Revision(watch);
		return state.dump();
	}

	void Bind(Scene& scene, Entity root, const std::string& path, const Watch& watch)
	{
		auto& link = *scene.prefabs.GetComponent(root);
		link.source = path;
		link.key = NewKey();
		link.baseline = Snapshot(scene, Tree(scene, root), watch);
	}

	// A variant stores an ordinary, renderable scene plus a link to its base.
	// Nested instances use exactly the same merge as a variant's root.
	struct Resolver
	{
		Watch watch;
		std::set<std::string> stack;

		Entity Fail(const std::string& message)
		{
			watch.error = message;
			return INVALID_ENTITY;
		}

		Entity Load(const std::string& filename, Scene& result)
		{
			const std::string path = Path(filename);
			if (!EditorComponent::IsPrefabFile(path))
				return Fail("Invalid prefab path");
			if (stack.size() >= 24 || !stack.insert(path).second)
				return Fail("Circular or excessively deep prefab reference");
			watch.files[path] = Stamp(path);
			wi::Archive input(path, true, false);
			if (!input.IsOpen())
				return Fail("Missing or unreadable: " + wi::helper::GetFileNameFromPath(path));
			result.Serialize(input);
			Entity root = AssetRoot(result);
			if (root == INVALID_ENTITY)
				return Fail("Expected a single prefab root");

			std::vector<Entity> links;
			for (size_t i = 0; i < result.prefabs.GetCount(); ++i)
			{
				const Entity id = result.prefabs.GetEntity(i);
				if (!Link(result, id))
					continue;
				Entity owner = Parent(result, id);
				while (owner != INVALID_ENTITY && !Link(result, owner))
					owner = Parent(result, owner);
				if (owner == INVALID_ENTITY)
					links.push_back(id);
			}
			for (Entity id : links)
			{
				auto source = std::make_unique<Scene>();
				Entity original = Load(Link(result, id)->source, *source);
				if (original == INVALID_ENTITY)
					return INVALID_ENTITY;
				Scene replacement;
				if (!Build(result, id, *source, original, replacement, Action::Reload, ""))
					return INVALID_ENTITY;
				result.Entity_Remove(id);
				result.Merge(replacement);
			}
			stack.erase(path);
			return root;
		}

		bool Build(Scene& live, Entity id, Scene& source, Entity original, Scene& replacement,
			Action action, const std::string& property)
		{
			const auto& link = *Link(live, id);
			Tree local(live, id), upstream(source, original);
			Changes changes;
			if (!(action == Action::Revert && property.empty()) && !Diff(live, local, link.baseline, changes))
			{
				watch.error = "Local hierarchy changed. Unpack or save a copy first.";
				return false;
			}
			if (action == Action::Revert && !property.empty())
			{
				changes.erase(std::remove_if(changes.begin(), changes.end(),
					[&](const Change& c) { return c.ID() == property; }), changes.end());
			}
			const auto baseline = Snapshot(source, upstream, watch);
			if (CopyTree(source, original, replacement, &local) != id ||
				!Patch(replacement, Tree(replacement, id), changes))
			{
				watch.error = "An override target changed in the source. Instance kept.";
				return false;
			}
			auto& newLink = *replacement.prefabs.GetComponent(id);
			newLink = link;
			newLink.baseline = baseline;
			*replacement.transforms.GetComponent(id) = *live.transforms.GetComponent(id);
			if (auto* h = live.hierarchy.GetComponent(id))
				replacement.hierarchy.Create(id) = *h;
			return true;
		}
	};

	bool WriteAsset(Scene& scene, const std::string& path, bool replace)
	{
		// Stage in the destination directory so relative resource paths survive.
		const std::string staged = path + "." + std::to_string(NewKey()) + ".tmp";
		wi::Archive output(staged, false);
		scene.Serialize(output);
		bool ok = output.SaveFile(staged);
		output.SetReadModeAndResetPos(true);
		std::error_code ec;
		if (ok && (replace || !wi::helper::FileExists(path)))
		{
			fs::rename(fs::u8path(staged), fs::u8path(path), ec);
			if (!ec)
				return true;
		}
		fs::remove(fs::u8path(staged), ec);
		return false;
	}

	bool Changed(const Watch& watch)
	{
		for (const auto& [file, time] : watch.files)
		{
			if (Stamp(file) != time)
				return true;
		}
		return false;
	}
}

bool EditorComponent::PreparePrefab(Scene& scene, const std::string& filename)
{
	const Entity root = AssetRoot(scene);
	if (root == INVALID_ENTITY)
	{
		PostSaveText("Prefab needs one transform root with all children attached.");
		return false;
	}
	Resolver resolver;
	resolver.stack.insert(Path(filename));
	for (size_t i = 0; i < scene.prefabs.GetCount(); ++i)
	{
		const auto& link = scene.prefabs[i];
		if (!link.source.empty() && !resolver.watch.files.count(Path(link.source)))
		{
			Scene check;
			if (resolver.Load(link.source, check) == INVALID_ENTITY)
			{
				PostSaveText(resolver.watch.error);
				return false;
			}
		}
	}
	return true;
}

Entity EditorComponent::PlacePrefab(const std::string& filename, const XMFLOAT3& position)
{
	Resolver resolver;
	Scene instance;
	Entity root = resolver.Load(filename, instance);
	if (root == INVALID_ENTITY)
	{
		PostSaveText(resolver.watch.error);
		return INVALID_ENTITY;
	}
	resolver.watch.source = Path(filename);
	Bind(instance, root, resolver.watch.source, resolver.watch);
	GetCurrentEditorScene().prefabWatches[root] = resolver.watch;
	auto* transform = instance.transforms.GetComponent(root);
	transform->translation_local = position;
	transform->SetDirty();
	transform->UpdateTransform();
	GetCurrentScene().Merge(instance);

	auto& history = AdvanceHistory();
	history << HISTORYOP_ADD;
	RecordSelection(history);
	ClearSelected();
	AddSelected(root);
	RecordSelection(history);
	RecordEntity(history, root);
	componentsWnd.RefreshEntityTree();
	PostSaveText("Placed: ", wi::helper::GetFileNameFromPath(filename), 1);
	return root;
}

Entity EditorComponent::PrefabRoot(Entity entity) const
{
	const auto& scene = GetCurrentScene();
	while (entity != INVALID_ENTITY && !Link(scene, entity))
		entity = Parent(scene, entity);
	return entity;
}

bool EditorComponent::EditPrefab(Entity root, PrefabAction action, const std::string& property, const std::string& variant)
{
	Scene& scene = GetCurrentScene();
	const auto* link = Link(scene, root);
	if (!link || !scene.transforms.Contains(root))
		return false;
	const std::string path = Path(link->source);
	auto& watch = GetCurrentEditorScene().prefabWatches[root];

	if (action == PrefabAction::Open)
	{
		for (int i = 0; i < (int)scenes.size(); ++i)
		{
			if (Path(scenes[i]->path) == path)
			{
				SetCurrentScene(i);
				return true;
			}
		}
		if (!IsPrefabFile(path) || !wi::helper::FileExists(path))
			return false;
		NewScene();
		Open(path);
		return true;
	}

	auto begin = [&]() -> wi::Archive& {
		auto& history = AdvanceHistory();
		history << HISTORYOP_COMPONENT_DATA;
		RecordEntity(history, root);
		return history;
	};

	if (action == PrefabAction::Unpack || action == PrefabAction::UnpackAll || action == PrefabAction::ToggleAuto)
	{
		auto& history = begin();
		for (size_t i = 0; i < scene.prefabs.GetCount(); ++i)
		{
			Entity id = scene.prefabs.GetEntity(i);
			if (id == root || (action == PrefabAction::UnpackAll && scene.Entity_IsDescendant(id, root)))
			{
				auto& node = scene.prefabs[i];
				if (action == PrefabAction::ToggleAuto)
					node.automatic = !node.automatic;
				else
				{
					node.source.clear();
					node.baseline.clear();
				}
			}
		}
		RecordEntity(history, root);
		componentsWnd.RefreshEntityTree();
		return true;
	}

	Resolver resolver;
	resolver.watch.source = path;
	Scene source;
	const Entity original = resolver.Load(path, source);
	watch = resolver.watch;
	auto fail = [&](const std::string& text) {
		watch.error = text;
		PostSaveText(text);
		return false;
	};
	if (original == INVALID_ENTITY)
		return fail(resolver.watch.error);

	if (action == PrefabAction::Refresh)
	{
		const auto state = Json::parse(link->baseline, nullptr, false);
		if (state.contains("@revision") && state["@revision"] == Revision(watch))
			return true; // Merely opening an up-to-date scene must not modify it.
	}

	if (action == PrefabAction::Apply || action == PrefabAction::Variant)
	{
		const bool creating = action == PrefabAction::Variant;
		const std::string target = creating ? Path(variant) : path;
		if (!IsPrefabFile(target) || (creating && (watch.files.count(target) || wi::helper::FileExists(target))))
			return fail("Choose a new .prefab.wiscene file for the variant.");
		for (const auto& tab : scenes)
			if (Path(tab->path) == target)
				return fail("Close the source tab before applying changes.");

		Changes changes;
		if (!Diff(scene, Tree(scene, root), link->baseline, changes))
			return fail("Local hierarchy changed. Save a new prefab instead.");
		if (creating)
			Bind(source, original, path, watch);
		else if (!property.empty())
			changes.erase(std::remove_if(changes.begin(), changes.end(),
				[&](const Change& c) { return c.ID() != property; }), changes.end());
		if (!creating && changes.empty())
			return fail("No overrides to apply.");
		if (!Patch(source, Tree(source, original), changes))
			return fail("Cannot find the overridden property in the source.");
		if (creating)
		{
			if (auto* name = source.names.GetComponent(original))
				name->name = wi::helper::RemoveExtension(wi::helper::RemoveExtension(wi::helper::GetFileNameFromPath(target)));
		}
		if (creating)
		{
			if (Changed(watch) || !WriteAsset(source, target, false))
				return fail("Variant write failed or its base changed. Reload and try again.");
			RegisterRecentlyUsed(target);
			PostSaveText("Variant saved: ", wi::helper::GetFileNameFromPath(target));
			return true;
		}
	}

	// Validate every retained override before committing even a single-field apply.
	Scene replacement;
	if (!resolver.Build(scene, root, source, original, replacement, action, property))
		return fail(resolver.watch.error);
	if (action == PrefabAction::Apply)
	{
		if (Changed(watch) || !WriteAsset(source, path, true))
			return fail("Prefab write failed or the source changed. Reload and try again.");
		watch.files[path] = Stamp(path);
		replacement.prefabs.GetComponent(root)->baseline = Snapshot(source, Tree(source, original), watch);
	}
	auto& history = begin();
	scene.Entity_Remove(root);
	scene.Merge(replacement);
	RecordEntity(history, root);
	componentsWnd.RefreshEntityTree();
	return true;
}

void EditorComponent::SaveVariantAs(Entity root)
{
	const uint64_t tab = GetCurrentEditorScene().id;
	wi::helper::FileDialogParams params;
	params.type = wi::helper::FileDialogParams::SAVE;
	params.description = "Wicked prefab variant (*.prefab.wiscene)";
	params.extensions.push_back("wiscene");
	wi::helper::FileDialog(params, [this, root, tab](const std::string& file) {
		wi::eventhandler::Subscribe_Once(wi::eventhandler::EVENT_THREAD_SAFE_POINT, [this, root, tab, file](uint64_t) {
			if (tab != GetCurrentEditorScene().id || file.empty())
				return;
			std::string target = file;
			if (!IsPrefabFile(target))
			{
				if (wi::helper::toUpper(wi::helper::GetExtensionFromFileName(target)) == "WISCENE")
					target = wi::helper::RemoveExtension(target);
				target += ".prefab.wiscene";
			}
			EditPrefab(root, PrefabAction::Variant, "", target);
		});
	});
}

void EditorComponent::UpdatePrefabs(float dt)
{
	if (scenes.empty())
		return;
	auto& tab = GetCurrentEditorScene();
	Scene& scene = tab.scene;
	auto& ui = componentsWnd;
	Entity root = translator.selected.empty() ? INVALID_ENTITY : PrefabRoot(translator.selected.back().entity);
	const bool selectionChanged = root != ui.prefabRoot;
	ui.prefabRoot = root;
	prefabTimer -= dt;
	if (prefabTimer > 0 && !selectionChanged)
		return;

	if (prefabTimer <= 0)
	{
		if (translator.IsInteracting() || GetGUI().IsTyping() || wi::input::Down(wi::input::MOUSE_BUTTON_LEFT) || save_in_progress)
			return;
		prefabTimer = 1;
		std::vector<Entity> pending;
		for (size_t i = 0; i < scene.prefabs.GetCount(); ++i)
		{
			const auto& node = scene.prefabs[i];
			if (node.source.empty() || !node.automatic)
				continue;
			const Entity id = scene.prefabs.GetEntity(i);
			// The outer link resolves the complete dependency graph in one pass.
			if (PrefabRoot(Parent(scene, id)) != INVALID_ENTITY)
				continue;
			auto& watch = tab.prefabWatches[id];
			if (watch.source != node.source || Changed(watch))
				pending.push_back(id);
		}
		for (Entity id : pending)
			EditPrefab(id, PrefabAction::Refresh);
		for (auto it = tab.prefabWatches.begin(); it != tab.prefabWatches.end(); )
		{
			if (!Link(scene, it->first))
				it = tab.prefabWatches.erase(it);
			else
				++it;
		}
	}

	const auto* link = Link(scene, root);
	if (!link)
	{
		ui.prefabRoot = INVALID_ENTITY;
		return;
	}
	const auto& watch = tab.prefabWatches[root];
	const bool missing = Stamp(link->source) == 0;
	Tree tree(scene, root);
	Changes changes;
	const bool cleanStructure = Diff(scene, tree, link->baseline, changes);
	int count = 0;
	for (size_t i = 0; i < scene.prefabs.GetCount(); ++i)
		if (scene.prefabs[i].source == link->source)
			++count;
	const std::string status = missing ? "Missing source" : !watch.error.empty() ? "Check source" :
		!cleanStructure ? "Hierarchy changed" : "Connected";
	ui.prefabInfo.SetText(ICON_FA_CUBE "  " + wi::helper::GetFileNameFromPath(link->source) + "\n" +
		status + "   |   Instances: " + std::to_string(count));
	ui.prefabInfo.SetTooltip(link->source + "\n" + watch.error);
	const bool nested = PrefabRoot(Parent(scene, root)) != INVALID_ENTITY;
	ui.prefabAuto.SetText(nested ? "Auto: parent" : link->automatic ? "Auto: on" : "Auto: off");
	ui.prefabAuto.SetEnabled(!nested);
	ui.prefabOpen.SetEnabled(!missing);
	ui.prefabReload.SetEnabled(!missing);
	ui.prefabVariant.SetEnabled(!missing && cleanStructure);
	ui.prefabApply.SetEnabled(!missing && cleanStructure && !changes.empty());
	ui.prefabRevert.SetEnabled(!missing);
	if (selectionChanged || ui.prefabProperties.GetState() != wi::gui::WIDGETSTATE::ACTIVE)
	{
		const int index = ui.prefabProperties.GetSelected();
		const std::string old = !selectionChanged && index > 0 && index <= (int)ui.prefabPropertyIDs.size() ?
			ui.prefabPropertyIDs[index - 1] : "";
		ui.prefabProperties.ClearItems();
		ui.prefabPropertyIDs.clear();
		ui.prefabProperties.AddItem("All overrides (" + std::to_string(changes.size()) + ")");
		for (const auto& change : changes)
		{
			const auto* name = scene.names.GetComponent(tree.nodes.at(change.key));
			ui.prefabProperties.AddItem((name ? name->name : change.key) + " / " + change.field);
			ui.prefabPropertyIDs.push_back(change.ID());
			if (change.ID() == old)
				ui.prefabProperties.SetSelectedWithoutCallback((int)ui.prefabPropertyIDs.size());
		}
	}
}
