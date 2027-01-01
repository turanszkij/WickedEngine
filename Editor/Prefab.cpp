#include "stdafx.h"
#include "Editor.h"
#include "json.hpp"
#include <array>
#include <iomanip>
#include <sstream>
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
			initialize = initialize || Link(scene, root) != nullptr;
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

	// Track opaque component payloads as well as the individual inspector fields.
	// Runtime entity IDs change between loads, so compare references by source key.
	uint64_t Fingerprint(const uint8_t* data, size_t size)
	{
		uint64_t hash = 14695981039346656037ull;
		for (size_t i = 0; i < size; ++i)
			hash = (hash ^ data[i]) * 1099511628211ull;
		return hash;
	}

	void ComponentState(Scene& scene, const Tree& tree, Json& result)
	{
		wi::unordered_map<Entity, uint64_t> keys;
		for (const auto& [key, id] : tree.nodes)
			keys[id] = Fingerprint((const uint8_t*)key.data(), key.size());
		EntitySerializer seri;
		seri.comparison_ids = &keys;
		seri.componentlibrary = &scene.componentLibrary;
		for (auto& entry : scene.componentLibrary.entries)
			seri.library_versions[entry.first] = entry.second.version;

		wi::Archive bytes;
		// Exclude fields handled by the per-property merge from the fallback
		// fingerprint. Only copies are normalized; the live scene stays intact.
		auto normalized = std::make_unique<Scene>();
		for (const auto& [key, id] : tree.nodes)
		{
			auto& hashes = result[key]["@opaque"] = Json::object();
			if (auto* m = scene.materials.GetComponent(id))
			{
				auto& copy = normalized->materials.Create(id);
				copy = *m;
				copy.SetDirty(false);
			}
			if (auto* obj = scene.objects.GetComponent(id))
				normalized->objects.Create(id) = *obj;
			if (auto* light = scene.lights.GetComponent(id))
				normalized->lights.Create(id) = *light;
			if (auto* camera = scene.cameras.GetComponent(id))
			{
				auto& copy = normalized->cameras.Create(id);
				copy = *camera;
				copy.SetDirty(false);
			}
			Properties(*normalized, id, false, [](const char*, auto& value) {
				value = {};
				return true;
			});
			for (auto& entry : scene.componentLibrary.entries)
			{
				auto* manager = entry.second.component_manager.get();
				if (manager == &scene.names || manager == &scene.layers || manager == &scene.transforms ||
					manager == &scene.hierarchy || manager == &scene.prefabs || !manager->Contains(id))
					continue;
				auto* copy = normalized->componentLibrary.entries.at(entry.first).component_manager.get();
				if (copy->Contains(id))
					manager = copy;
				bytes.SetReadModeAndResetPos(false);
				seri.version = entry.second.version;
				manager->Component_Serialize(id, bytes, seri);
				wi::jobsystem::Wait(seri.ctx);
				hashes[entry.first] = Fingerprint(bytes.GetData(), bytes.GetPos());
			}
		}
	}

	struct Change
	{
		std::string key, field;
		Json value;
		std::string component;
		std::string ID() const { return key + ":" + field; }
	};
	using Changes = std::vector<Change>;

	bool Diff(Scene& scene, const Tree& tree, const std::string& baseline, Changes& changes)
	{
		if (!tree.valid)
			return false;
		const auto old = Json::parse(baseline, nullptr, false);
		if (!old.is_object() || !old.contains("root"))
			return false;
		auto now = Capture(scene, tree);
		ComponentState(scene, tree, now);
		for (const auto& [key, previous] : old.items())
			if (key != "@revision" && !now.contains(key))
				changes.push_back({key, "Remove child", previous.value("Name", key)});
		for (const auto& [key, fields] : now.items())
		{
			if (!old.contains(key))
			{
				changes.push_back({key, "Add child", fields.value("Name", key)});
				continue;
			}
			const auto& prev = old[key];
			if (!prev.is_object() || !prev.contains("@components") || !prev["@components"].is_array())
				return false;
			bool structural = false;
			auto changedComponent = [&](const std::string& type, const char* op) {
				changes.push_back({key, op + type.substr(type.rfind(':') + 1), op, type});
				structural = true;
			};
			const auto& types = fields["@components"];
			const auto& before = prev["@components"];
			for (const auto& type : types)
			{
				if (std::find(before.begin(), before.end(), type) == before.end())
					changedComponent(type.get<std::string>(), "Add ");
				else if (prev.contains("@opaque") && prev["@opaque"].contains(type.get<std::string>()) &&
					fields["@opaque"].contains(type.get<std::string>()) &&
					prev["@opaque"][type.get<std::string>()] != fields["@opaque"][type.get<std::string>()])
					changedComponent(type.get<std::string>(), "Edit ");
			}
			for (const auto& type : before)
			{
				if (!type.is_string())
					return false;
				if (std::find(types.begin(), types.end(), type) == types.end())
					changedComponent(type.get<std::string>(), "Remove ");
			}
			if (fields["@parent"] != prev.value("@parent", std::string()))
				changes.push_back({key,"Reparent",fields["@parent"]});
			for (const auto& [field, value] : fields.items())
			{
				if (field.empty() || field.front() == '@')
					continue;
				if (!prev.contains(field) && structural)
					continue;
				if (prev.contains(field) && prev[field] == value)
					continue;
				if (value.is_null())
					return false;
				changes.push_back({key,field,value});
			}
		}
		return true;
	}

	// Stage structural overrides in a private scene. Reuse IDs on reload;
	// allocate new ones when committing additions to an asset on disk.
	bool Patch(Scene& scene, const Tree& tree, const Changes& changes, Scene& local, Entity localRoot, bool reuse)
	{
		Tree live(local, localRoot);
		auto nodes = tree.nodes;
		EntitySerializer reader, writer;
		for (const auto& c : changes)
		{
			if (c.field == "Add child" && !nodes.count(c.key))
				nodes[c.key] = reuse ? live.nodes.at(c.key) : CreateEntity();
		}
		for (const auto& [key,id] : live.nodes)
			if (nodes.count(key))
				reader.remap[id] = nodes.at(key);
		for (const auto& c : changes)
		{
			if (c.field == "Add child")
			{
				if (tree.nodes.count(c.key))
					continue;
				wi::Archive data;
				local.Entity_Serialize(data, writer, live.nodes.at(c.key), Scene::EntitySerializeFlags::NONE);
				data.SetReadModeAndResetPos(true);
				scene.Entity_Serialize(data, reader, INVALID_ENTITY, Scene::EntitySerializeFlags::NONE);
			}
			else if (c.field == "Remove child")
			{
				if (nodes.count(c.key))
				{
					scene.Entity_Remove(nodes.at(c.key), false);
					nodes.erase(c.key);
				}
			}
		}
		for (const auto& c : changes)
		{
			if (c.field == "Remove child" || c.field == "Add child")
				continue;
			if (!nodes.count(c.key))
				return false;
			const Entity id = nodes.at(c.key);
			if (c.field == "Reparent")
			{
				const auto key = c.value.get<std::string>();
				if (!nodes.count(key))
					return false;
				auto* h = scene.hierarchy.GetComponent(id);
				if (!h)
					h = &scene.hierarchy.Create(id);
				h->parentID = nodes.at(key);
			}
			if (!c.component.empty())
			{
				auto& entry = scene.componentLibrary.entries;
				if (!entry.count(c.component) || c.component == "wi::scene::Scene::prefabs")
					return false;
				auto& dest = entry.at(c.component);
				auto& src = local.componentLibrary.entries.at(c.component);
				auto* manager = dest.component_manager.get();
				if (manager->Contains(id))
					manager->Remove(id);
				if (c.value == "Remove ")
					continue;
				wi::Archive data;
				writer.componentlibrary = &local.componentLibrary;
				reader.componentlibrary = &scene.componentLibrary;
				writer.version = reader.version = dest.version;
				src.component_manager->Component_Serialize(live.nodes.at(c.key), data, writer);
				wi::jobsystem::Wait(writer.ctx);
				data.SetReadModeAndResetPos(true);
				manager->Component_Serialize(id, data, reader);
				wi::jobsystem::Wait(reader.ctx);
			}
		}
		Tree check(scene, tree.nodes.at("root"));
		if (!check.valid || check.nodes.size() != nodes.size())
			return false;
		for (const Change& change : changes)
		{
			if (!change.component.empty() || change.field == "Add child" || change.field == "Remove child" || change.field == "Reparent")
				continue;
			auto found = nodes.find(change.key);
			if (found == nodes.end())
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
		ComponentState(scene, tree, state);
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
			if (wi::helper::FileSize(path) < sizeof(wi::Archive::Header))
				return Fail("Missing or truncated: " + wi::helper::GetFileNameFromPath(path));
			wi::Archive input(path, true, false);
			if (!input.IsOpen() || input.GetPos() >= input.GetSize())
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
			const auto link = *Link(live, id);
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
				!Patch(replacement, Tree(replacement, id), changes, live, id, true))
			{
				watch.error = "An override target changed in the source. Instance kept.";
				return false;
			}
			auto& newLink = *replacement.prefabs.GetComponent(id);
			const auto exposed = newLink.exposed;
			newLink = link;
			newLink.exposed = exposed;
			newLink.baseline = baseline;
			*replacement.transforms.GetComponent(id) = *live.transforms.GetComponent(id);
			if (auto* h = live.hierarchy.GetComponent(id))
				replacement.hierarchy.Create(id) = *h;
			return true;
		}
	};

	bool WriteAsset(EditorComponent& editor, Scene& scene, const std::string& path, bool replace)
	{
		// Stage in the destination directory so relative resource paths survive.
		const std::string staged = path + "." + std::to_string(NewKey()) + ".tmp";
		// Streaming uses the archive name after the staged file is renamed.
		wi::Archive output(path, false);
		auto thumbnail = editor.RenderPrefabThumbnail(scene);
		if (thumbnail.IsValid())
			output.SetThumbnailAndResetPos(thumbnail);
		scene.Serialize(output, wi::resourcemanager::Mode::EMBED_FILE_DATA);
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

// Cache resolved templates only. Every editable placement still gets fresh
// component IDs, and a change to a transitive dependency invalidates the entry.
struct EditorComponent::PrefabCacheEntry
{
	Scene scene;
	Watch watch;
	Entity root = INVALID_ENTITY;
	wi::jobsystem::context loading;
	wi::primitive::AABB bounds;
	std::vector<wi::renderer::RenderableTriangle> preview;
	bool previewReady = false;
	bool boxOnly = false;
};

void EditorComponent::PreloadPrefab(const std::string& filename)
{
	const auto path = Path(filename);
	if (!IsPrefabFile(path))
		return;
	auto it = prefabCache.find(path);
	if (it != prefabCache.end())
	{
		auto& old = *it->second;
		if (wi::jobsystem::IsBusy(old.loading) || (old.root != INVALID_ENTITY && !Changed(old.watch)))
			return;
		prefabCache.erase(it);
	}
	if (prefabCache.size() >= 8)
	{
		auto evict = std::find_if(prefabCache.begin(), prefabCache.end(), [](const auto& pair) {
			return !wi::jobsystem::IsBusy(pair.second->loading);
		});
		if (evict == prefabCache.end())
			return;
		prefabCache.erase(evict);
	}
	auto entry = std::make_shared<PrefabCacheEntry>();
	prefabCache[path] = entry;
	wi::jobsystem::Execute(entry->loading, [entry, path](wi::jobsystem::JobArgs) {
		Resolver resolver;
		entry->root = resolver.Load(path, entry->scene);
		entry->watch = std::move(resolver.watch);
		entry->watch.source = path;
	});
}

Entity EditorComponent::PlacePrefab(const std::string& filename, const XMFLOAT3& position, const XMFLOAT4* rotation)
{
	const auto path = Path(filename);
	PreloadPrefab(path);
	auto it = prefabCache.find(path);
	if (it == prefabCache.end())
	{
		PostSaveText("Prefab queue full. Try again.");
		return INVALID_ENTITY;
	}
	auto& entry = *it->second;
	wi::jobsystem::Wait(entry.loading);
	if (!entry.root || Changed(entry.watch))
	{
		PostSaveText(entry.watch.error.empty() ? "Prefab changed during loading. Try again." : entry.watch.error);
		return INVALID_ENTITY;
	}
	Scene instance;
	const Entity root = CopyTree(entry.scene, entry.root, instance);
	if (!root)
		return INVALID_ENTITY;
	Bind(instance, root, path, entry.watch);
	GetCurrentEditorScene().prefabWatches[root] = entry.watch;
	auto* transform = instance.transforms.GetComponent(root);
	transform->translation_local = position;
	if (rotation)
		transform->rotation_local = *rotation;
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
	if (!Link(scene, root) || !scene.transforms.Contains(root))
		return false;
	// Tree indexing may add keys to newly created children and move components.
	const auto linkData = *Link(scene, root);
	const auto* link = &linkData;
	const std::string path = Path(link->source);
	auto& watch = GetCurrentEditorScene().prefabWatches[root];

	if (action == PrefabAction::Open)
	{
		if (!IsPrefabFile(path) || !wi::helper::FileExists(path))
			return false;
		OpenPrefabSource(path);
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

	if (action == PrefabAction::Restore)
	{
		const std::string backup = path + ".bak";
		for (const auto& other : scenes)
			if (Path(other->path) == path)
				return fail("Close the source tab first.");
		if (!wi::helper::FileExists(backup))
			return fail("No source backup available.");
		std::error_code ec;
		std::filesystem::rename(fs::u8path(backup), fs::u8path(path), ec);
		if (ec)
			return fail("Could not restore source backup.");
		return EditPrefab(root, PrefabAction::Reload);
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
		if (!Patch(source, Tree(source, original), changes, scene, root, false))
			return fail("Cannot find the overridden property in the source.");
		if (creating)
		{
			if (auto* name = source.names.GetComponent(original))
				name->name = wi::helper::RemoveExtension(wi::helper::RemoveExtension(wi::helper::GetFileNameFromPath(target)));
		}
		if (creating)
		{
			if (Changed(watch) || !WriteAsset(*this, source, target, false))
				return fail("Variant write failed or its base changed. Reload and try again.");
			RegisterRecentlyUsed(target);
			PostSaveText("Variant saved: ", wi::helper::GetFileNameFromPath(target));
			return true;
		}
	}

	// Do not choose a winner silently when the same property changed on disk.
	if (action == PrefabAction::Refresh)
	{
		Tree incoming(source, original), current(scene, root);
		Changes disk, edits;
		if (Diff(source, incoming, link->baseline, disk) && Diff(scene, current, link->baseline, edits))
		{
			for (const auto& a : edits)
				for (const auto& b : disk)
					if (a.ID() == b.ID() && (a.value != b.value || !a.component.empty()))
						return fail("Conflict: " + a.field + ". Reload keeps local edits. Revert accepts the source.");
		}
	}

	// A property-only refresh need not recreate meshes, physics or script objects.
	if (action == PrefabAction::Refresh || action == PrefabAction::Reload)
	{
		Tree incoming(source, original), current(scene, root);
		Changes remote, local;
		auto simple = [](const Change& c) {
			return c.component.empty() && c.field != "Add child" && c.field != "Remove child" && c.field != "Reparent";
		};
		if (Diff(source, incoming, link->baseline, remote) && Diff(scene, current, link->baseline, local) &&
			std::all_of(remote.begin(), remote.end(), simple) && std::all_of(local.begin(), local.end(), simple))
		{
			std::set<std::string> overrides;
			for (const auto& c : local)
				overrides.insert(c.ID());
			remote.erase(std::remove_if(remote.begin(), remote.end(), [&](const Change& c) {
				return overrides.count(c.ID()) != 0;
			}), remote.end());
			auto& history = begin();
			Patch(scene, current, remote, scene, root, true);
			scene.prefabs.GetComponent(root)->baseline = Snapshot(source, incoming, watch);
			RecordEntity(history, root);
			componentsWnd.RefreshEntityTree();
			return true;
		}
	}

	// Validate every retained override before committing even a single-field apply.
	Scene replacement;
	if (!resolver.Build(scene, root, source, original, replacement, action, property))
		return fail(resolver.watch.error);
	if (action == PrefabAction::Apply)
	{
		if (Changed(watch) || !BackupPrefabFile(path) || !WriteAsset(*this, source, path, true))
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

wi::Color EditorComponent::GetPrefabColor(Entity root) const
{
	const auto& watches = GetCurrentEditorScene().prefabWatches;
	const auto it = watches.find(root);
	if (it != watches.end())
	{
		if (!it->second.error.empty())
			return wi::Color::Error();
		if (it->second.files.size() > 1)
			return wi::Color(192, 165, 255);
	}
	return wi::Color(112, 198, 255);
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
	if (selectionChanged)
		ui.overrideFields.clear();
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

	// Theme colors still take precedence on the selected or hovered row.
	for (int i = 0; i < ui.entityTree.GetItemCount(); ++i)
	{
		const Entity id = ui.entityTree.GetItem(i).userdata;
		if (Link(scene, id))
			ui.entityTree.SetItemTextColor(i, GetPrefabColor(id));
	}

	UpdatePrefabParameters();
	const auto* link = Link(scene, root);
	if (!link)
	{
		ui.prefabRoot = INVALID_ENTITY;
		return;
	}
	const auto& watch = tab.prefabWatches[root];
	const auto stamp = Stamp(link->source);
	const bool missing = stamp == 0;
	Tree tree(scene, root);
	link = Link(scene, root);
	Changes changes;
	const bool cleanStructure = Diff(scene, tree, link->baseline, changes);
	ui.overrideFields.clear();
	for (const auto& change : changes)
	{
		const auto it = tree.nodes.find(change.key);
		if (it != tree.nodes.end())
			ui.overrideFields[{it->second, change.field}] = change.ID();
	}
	int count = 0;
	for (size_t i = 0; i < scene.prefabs.GetCount(); ++i)
		if (scene.prefabs[i].source == link->source)
			++count;
	const bool conflict = !watch.error.empty() || !cleanStructure;
	const std::string status = missing ? "Missing" : conflict ? "Check link" : !changes.empty() ? "Modified" : "Connected";
	const auto color = missing || conflict ? wi::Color::Error() : !changes.empty() ?
		wi::Color(255, 201, 86) : wi::Color(113, 225, 202);
	ui.prefabInfo.font.params.color = color;
	ui.prefabInfo.SetText(ICON_FA_CUBE "  " + wi::helper::GetFileNameFromPath(link->source) + "\n" +
		status + "   |   Instances: " + std::to_string(count));
	ui.prefabInfo.SetTooltip(link->source + "\n" + watch.error);
	if (ui.previewPath != link->source || ui.previewStamp != stamp)
	{
		ui.previewPath = link->source;
		ui.previewStamp = stamp;
		wi::Resource image;
		if (!missing)
		{
			auto texture = wi::Archive::PeekThumbnail(link->source);
			if (texture.IsValid())
				image.SetTexture(texture);
		}
		ui.prefabPreview.SetImage(image);
		ui.prefabPreview.SetText(image.IsValid() ? "" : ICON_FA_CUBE);
		if (image.IsValid())
			ui.prefabPreview.SetColor(wi::Color::White(), wi::gui::IDLE);
	}
	const bool nested = PrefabRoot(Parent(scene, root)) != INVALID_ENTITY;
	ui.prefabAuto.SetText(nested ? "Auto: parent" : link->automatic ? "Auto: on" : "Auto: off");
	ui.prefabAuto.SetEnabled(!nested);
	ui.prefabOpen.SetEnabled(!missing);
	ui.prefabPreview.SetEnabled(!missing);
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
		ui.prefabValueText.clear();
		ui.prefabProperties.AddItem("All overrides (" + std::to_string(changes.size()) + ")");
		ui.prefabValueText.push_back(missing ? "Use Instance tools to relink the source." :
			conflict ? (watch.error.empty() ? "Local structure changed" : watch.error) :
			changes.empty() ? "No overrides. Root placement stays local." : "Choose an override to compare values.");
		const auto base = Json::parse(link->baseline, nullptr, false);
		auto describe = [](const Json& value) -> std::string {
			if (value.is_number_float())
			{
				std::ostringstream out;
				out << std::setprecision(4) << value.get<double>();
				return out.str();
			}
			if (value.is_array() && value.size() <= 4)
			{
				std::ostringstream out;
				out << std::setprecision(3);
				for (const auto& x : value)
					out << (x.is_number() ? x.get<double>() : 0.0) << " ";
				return out.str();
			}
			return value.is_string() ? value.get<std::string>() : value.dump();
		};
		for (const auto& change : changes)
		{
			const auto it = tree.nodes.find(change.key);
			const auto* name = it == tree.nodes.end() ? nullptr : scene.names.GetComponent(it->second);
			ui.prefabProperties.AddItem((name ? name->name : change.key) + " / " + change.field);
			ui.prefabPropertyIDs.push_back(change.ID());
			const auto before = base.contains(change.key) && base[change.key].contains(change.field) ?
				describe(base[change.key][change.field]) : "(new)";
			ui.prefabValueText.push_back("Source: " + before + "\nLocal: " + describe(change.value));
			if (change.ID() == old)
				ui.prefabProperties.SetSelectedWithoutCallback((int)ui.prefabPropertyIDs.size());
		}
		const int selected = std::max(0, ui.prefabProperties.GetSelected());
		ui.prefabValues.SetText(ui.prefabValueText[selected]);
		ui.prefabValues.SetTooltip(ui.prefabValueText[selected]);
	}
}

#include "PrefabTools.inl"
#include "PrefabLibrary.inl"
