// Included by Prefab.cpp so catalog and editing operations share the prefab resolver.
namespace
{
	std::string AssetName(const std::string& path)
	{
		auto name = wi::helper::GetFileNameFromPath(path);
		if (EditorComponent::IsPrefabFile(path))
			name.resize(name.size() - sizeof(".prefab.wiscene") + 1);
		return name;
	}

	std::string CatalogKey(const std::string& path)
	{
		return "prefab_" + std::to_string(wi::helper::HashByteData((const uint8_t*)path.data(), path.size()));
	}

	// Read only the component directory, hierarchy and links. In particular,
	// don't instantiate scripts or upload textures for every scene in a folder.
	bool ReadAssetIndex(const std::string& path, PrefabLibraryWindow::Asset& item)
	{
		if (wi::helper::FileSize(path) < sizeof(wi::Archive::Header))
			return false;
		wi::Archive input(path, true, false);
		if (!input.IsOpen() || input.GetVersion() < 90 || input.GetPos() > input.GetSize() ||
			input.GetSize() - input.GetPos() < 3 * sizeof(uint64_t))
			return false;
		uint32_t reserved;
		uint64_t resources, end;
		input >> reserved >> resources >> end;
		const auto start = input.GetPos();
		if (resources <= start || end < resources || end > input.GetSize())
			return false;
		while (input.GetPos() < resources)
		{
			bool more;
			input >> more;
			if (!more)
				break;
			std::string name;
			uint64_t next, version;
			size_t count;
			input >> name >> next >> version >> count;
			if (next < input.GetPos() || next > resources)
				return false;
			if (count)
				item.components += " " + name.substr(name.rfind(':') + 1);
			input.Jump(next);
		}
		input.Jump(start);
		wi::ecs::ComponentLibrary library;
		auto& links = library.Register<PrefabComponent>("wi::scene::Scene::prefabs", 2);
		auto& parents = library.Register<HierarchyComponent>("wi::scene::Scene::hierarchy");
		EntitySerializer serializer;
		library.Serialize(input, serializer);
		for (size_t i = 0; i < links.GetCount(); ++i)
		{
			if (links[i].source.empty())
				continue;
			const auto source = Path(links[i].source);
			item.references.insert(source);
			if (EditorComponent::IsPrefabFile(path) && !parents.Contains(links.GetEntity(i)))
				item.base = source;
		}
		return true;
	}

	bool ConfirmFile(const std::string& question)
	{
		return wi::helper::messageBoxCustom(question, "Prefab library", "YesNo") == wi::helper::MessageBoxResult::Yes;
	}

	std::string DisplayValue(const Json& value)
	{
		if (value.is_string())
			return value.get<std::string>();
		if (value.is_array() || value.is_number_float())
		{
			std::ostringstream out;
			out << std::setprecision(4);
			for (const auto& part : value)
				if (part.is_number())
					out << part.get<double>() << " ";
			return out.str();
		}
		return value.dump();
	}
}

void PrefabLibraryWindow::Scan()
{
	auto previous = std::move(assets);
	assets.clear();
	std::set<std::string> files;
	auto collect = [&](const std::string& file) {
		if (wi::helper::toUpper(wi::helper::GetExtensionFromFileName(file)) == "WISCENE")
			files.insert(Path(file));
	};
	auto scan = [&](const std::string& dir, bool recursive) {
		if (dir.empty())
			return;
		std::error_code ec;
		fs::recursive_directory_iterator it(fs::u8path(dir), fs::directory_options::skip_permission_denied, ec);
		for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
		{
			if (!recursive || it->path().filename() == ".git")
				it.disable_recursion_pending();
			if (!it->is_regular_file(ec))
				continue;
			const auto bytes = it->path().generic_u8string();
			collect(std::string(bytes.begin(), bytes.end()));
		}
	};
	if (!folder.empty())
		scan(folder, true);
	else
	{
		for (const auto& dir : editor->recentFolders)
			scan(dir, false);
		for (const auto& path : editor->recentFilenames)
			collect(path);
		auto dir = editor->contentBrowserWnd.content_folder;
		if (!dir.empty())
		{
			scan(dir + "prefabs", true);
			scan(dir + "models", false);
		}
	}
	if (!current.empty())
		collect(current);
	for (const auto& scene : editor->scenes)
	{
		collect(scene->path);
		for (size_t i = 0; i < scene->scene.prefabs.GetCount(); ++i)
			collect(scene->scene.prefabs[i].source);
	}
	std::set<std::string> seen, groups;
	while (!files.empty())
	{
		auto file = *files.begin();
		files.erase(files.begin());
		if (file.empty() || !seen.insert(file).second || !Stamp(file))
			continue;
		Asset item;
		auto old = previous.find(file);
		if (old != previous.end() && old->second.stamp == Stamp(file))
			item = std::move(old->second);
		else
		{
			item.stamp = Stamp(file);
			if (!ReadAssetIndex(file, item))
				continue;
			const auto key = CatalogKey(file);
			auto& config = editor->main->config.GetSection("prefab_library");
			item.favorite = config.GetBool((key + "_favorite").c_str());
			item.category = config.GetText((key + "_category").c_str());
			item.tags = config.GetText((key + "_tags").c_str());
		}
		if (!item.category.empty())
			groups.insert(item.category);
		for (const auto& ref : item.references)
			if (EditorComponent::IsPrefabFile(ref))
				files.insert(ref);
		assets.emplace(file, std::move(item));
	}
	auto selected = categories.GetSelected() > 0 ? categories.GetItemText(categories.GetSelected()) : "";
	categories.ClearItems();
	categories.AddItem("All categories");
	categories.SetSelectedWithoutCallback(0);
	for (const auto& group : groups)
	{
		categories.AddItem(group);
		if (selected == group)
			categories.SetSelectedWithoutCallback((int)categories.GetItemCount() - 1);
	}
	Filter();
	browse.SetTooltip(folder.empty() ? "Choose a trusted project folder to scan recursively" : folder);
}

void PrefabLibraryWindow::Filter()
{
	tree.ClearItems();
	paths.clear();
	const auto group = categories.GetSelected() > 0 ? categories.GetItemText(categories.GetSelected()) : "";
	std::map<std::string, std::vector<std::string>> children;
	std::set<std::string> included;
	for (const auto& [file, asset] : assets)
	{
		if (!EditorComponent::IsPrefabFile(file) || (onlyFavorites && !asset.favorite) ||
			(!group.empty() && asset.category != group))
			continue;
		const auto text = AssetName(file) + " " + asset.tags + " " + asset.category + asset.components;
		if (!filter.empty() && wi::helper::toUpper(text).find(wi::helper::toUpper(filter)) == std::string::npos)
			continue;
		included.insert(file);
	}
	for (const auto& file : included)
	{
		const auto& parent = assets.at(file).base;
		children[included.count(parent) ? parent : ""].push_back(file);
	}
	// Never leave actions targeting an asset hidden by a filter. A missing
	// source opened for recovery must stay selected until the user relinks it.
	const bool recovering = instance && !current.empty() && !assets.count(current);
	if (IsVisible() && !overrides && !recovering && !included.count(current))
	{
		if (included.empty())
			SelectFile("");
		else
			SelectFile(children[""].empty() ? *included.begin() : children[""].front());
	}
	std::function<void(const std::string&, int)> append = [&](const std::string& path, int depth) {
		if (!included.erase(path))
			return;
		const auto& asset = assets.at(path);
		wi::gui::TreeList::Item row;
		row.name = (asset.favorite ? "* " : "") + AssetName(path);
		row.userdata = paths.size();
		row.level = depth;
		row.open = true;
		row.selected = path == current;
		row.textColor = asset.base.empty() ? wi::Color(112,198,255) :
			assets.count(asset.base) ? wi::Color(192,165,255) : wi::Color::Error();
		tree.AddItem(row);
		paths.push_back(path);
		if (depth < 24)
			for (const auto& child : children[path])
				append(child, depth + 1);
	};
	for (const auto& file : children[""])
		append(file, 0);
	while (!included.empty())
	{
		const auto file = *included.begin();
		append(file, 0);
	}
	tree.SetText("Inheritance  /  " + std::to_string(paths.size()));
	favorites.SetText(onlyFavorites ? "* Favorites" : "Favorites");
}

std::vector<std::string> PrefabLibraryWindow::References(const std::string& file) const
{
	std::set<std::string> affected = {file};
	std::vector<std::string> result;
	bool added;
	do
	{
		added = false;
		for (const auto& [path, item] : assets)
		{
			if (affected.count(path))
				continue;
			for (const auto& dependency : item.references)
				if (affected.count(dependency))
				{
					affected.insert(path);
					result.push_back(path);
					added = true;
					break;
				}
		}
	} while (added);
	for (const auto& scene : editor->scenes)
	{
		size_t count = 0;
		for (size_t i = 0; i < scene->scene.prefabs.GetCount(); ++i)
		{
			const auto& node = scene->scene.prefabs[i];
			if (!node.source.empty() && affected.count(Path(node.source)))
				++count;
		}
		if (count)
			result.push_back("Open: " + (scene->path.empty() ? "Untitled #" + std::to_string(scene->id) : scene->path) +
				" (" + std::to_string(count) + ")");
	}
	return result;
}

void PrefabLibraryWindow::SaveMetadata()
{
	if (!assets.count(current))
		return;
	auto& asset = assets.at(current);
	asset.category = category.GetValue();
	asset.tags = tags.GetValue();
	const auto key = CatalogKey(current);
	auto& config = editor->main->config.GetSection("prefab_library");
	config.Set((key + "_favorite").c_str(), asset.favorite);
	config.Set((key + "_category").c_str(), asset.category);
	config.Set((key + "_tags").c_str(), asset.tags);
	editor->main->config.Commit();
	favorite.SetText(asset.favorite ? "* Starred" : "Favorite");
	Scan();
}

bool PrefabLibraryWindow::Transfer(Entity root, const std::string& field, bool copying)
{
	auto& scene = editor->GetCurrentScene();
	if (copying)
	{
		if (!Link(scene, root))
			return false;
		auto snapshot = std::make_shared<Scene>();
		const auto id = CopyTree(scene, root, *snapshot);
		Changes changes;
		if (!id || !Link(*snapshot, id))
			return false;
		const auto baseline = Link(*snapshot, id)->baseline;
		if (!Diff(*snapshot, Tree(*snapshot, id), baseline, changes))
			return false;
		if (std::none_of(changes.begin(), changes.end(), [&](const Change& c) { return field.empty() || field == c.ID(); }))
			return false;
		clipboard = snapshot;
		copiedRoot = id;
		copiedField = field;
		return true;
	}
	if (!clipboard || !Link(scene, root))
		return false;
	Changes changes;
	if (!Diff(*clipboard, Tree(*clipboard, copiedRoot), Link(*clipboard, copiedRoot)->baseline, changes))
		return false;
	if (!copiedField.empty())
		changes.erase(std::remove_if(changes.begin(), changes.end(), [&](const Change& c) { return c.ID() != copiedField; }), changes.end());
	if (changes.empty())
		return false;
	wi::vector<Entity> roots = {root};
	for (auto& selection : editor->translator.selected)
	{
		Entity target = editor->PrefabRoot(selection.entity);
		if (target && std::find(roots.begin(), roots.end(), target) == roots.end())
			roots.push_back(target);
	}
	Scene staged;
	for (auto target : roots)
	{
		for (Entity p = Parent(scene, target); p; p = Parent(scene, p))
			if (std::find(roots.begin(), roots.end(), p) != roots.end())
				return false;
		Tree local(scene, target);
		Scene clone;
		if (!local.valid || CopyTree(scene, target, clone, &local) != target)
			return false;
		if (auto* parent = scene.hierarchy.GetComponent(target))
		{
			auto* copy = clone.hierarchy.GetComponent(target);
			if (!copy)
				copy = &clone.hierarchy.Create(target);
			*copy = *parent;
		}
		if (!Patch(clone, Tree(clone, target), changes, *clipboard, copiedRoot, false))
			return false;
		staged.Merge(clone);
	}
	auto& history = editor->AdvanceHistory();
	history << EditorComponent::HISTORYOP_COMPONENT_DATA;
	editor->RecordEntity(history, roots);
	for (auto target : roots)
		scene.Entity_Remove(target);
	scene.Merge(staged);
	editor->RecordEntity(history, roots);
	editor->componentsWnd.RefreshEntityTree();
	editor->prefabTimer = 0;
	return true;
}

bool PrefabLibraryWindow::ApplyBase(Entity root, const std::string& field)
{
	auto& scene = editor->GetCurrentScene();
	const auto* node = Link(scene, root);
	if (!node || field.empty())
		return false;
	const auto source = Path(node->source);
	Resolver resolver;
	Scene variant;
	auto id = resolver.Load(source, variant);
	if (!id || !Link(variant, id))
		return false;
	const auto parent = Link(variant, id)->source;
	for (const auto& openTab : editor->scenes)
		if (Path(openTab->path) == source || Path(openTab->path) == parent)
			return false;
	Changes local, inherited;
	const auto baseline = node->baseline;
	if (!Diff(scene, Tree(scene, root), baseline, local) ||
		!Diff(variant, Tree(variant, id), Link(variant, id)->baseline, inherited))
		return false;
	// Never write through a masking variant override. It would leave the
	// selected instance out of sync with the value just written.
	for (const auto& c : inherited)
		if (c.ID() == field)
			return false;
	for (const auto& c : local)
	{
		if (c.ID() != field || !c.component.empty() || c.field == "Reparent" || c.field == "Add child" || c.field == "Remove child")
			continue;
		Scene target;
		auto baseRoot = resolver.Load(parent, target);
		if (!baseRoot || !Patch(target, Tree(target, baseRoot), {c}, scene, root, false) ||
			Changed(resolver.watch) || !editor->BackupPrefabFile(parent) || !WriteAsset(*editor, target, parent, true))
			return false;
		return editor->EditPrefab(root, EditorComponent::PrefabAction::Reload);
	}
	return false;
}

bool PrefabLibraryWindow::Rewrite(const std::string& file, const std::string& parent)
{
	for (const auto& openTab : editor->scenes)
		if (Path(openTab->path) == file)
			return false;
	Resolver source;
	Scene live;
	auto root = source.Load(file, live);
	if (!root || !Link(live, root) || !assets.count(file) || assets.at(file).stamp != Stamp(file))
		return false;
	Scene replacement;
	Scene* output = &live;
	Resolver next;
	if (parent.empty())
	{
		auto* link = live.prefabs.GetComponent(root);
		link->source.clear();
		link->baseline.clear();
	}
	else
	{
		if (parent == file || parent == Link(live, root)->source)
			return false;
		next.stack.insert(file);
		Scene incoming;
		auto original = next.Load(parent, incoming);
		if (!original || next.watch.files.count(file) ||
			!next.Build(live, root, incoming, original, replacement, EditorComponent::PrefabAction::Reload, ""))
			return false;
		replacement.prefabs.GetComponent(root)->source = parent;
		output = &replacement;
	}
	if (Changed(source.watch) || Changed(next.watch) || !editor->BackupPrefabFile(file))
		return false;
	return WriteAsset(*editor, *output, file, true);
}

void PrefabLibraryWindow::Recover(Entity root)
{
	const auto* link = Link(editor->GetCurrentScene(), root);
	if (!link || Stamp(link->source))
		return;
	const auto missing = link->source;
	const auto baseline = Json::parse(link->baseline, nullptr, false);
	if (!baseline.is_object() || !baseline.contains("root"))
		return;
	std::vector<std::string> candidates;
	for (const auto& [file, asset] : assets)
	{
		if (!EditorComponent::IsPrefabFile(file))
			continue;
		// A stable child key match can detect renamed assets. For assets with
		// no children require the original filename as well.
		wi::Archive input(file, true, false);
		if (!input.IsOpen())
			continue;
		Scene candidate;
		candidate.Serialize(input);
		auto id = AssetRoot(candidate);
		if (!id)
			continue;
		Tree tree(candidate, id);
		if (tree.nodes.size() != baseline.size() - baseline.count("@revision"))
			continue;
		bool match = tree.nodes.size() > 1 || AssetName(file) == AssetName(missing);
		for (const auto& [key, entity] : tree.nodes)
			match &= baseline.contains(key);
		if (match)
			candidates.push_back(file);
	}
	if (candidates.size() > 1)
	{
		std::vector<std::string> named;
		for (const auto& candidate : candidates)
			if (AssetName(candidate) == AssetName(missing))
				named.push_back(candidate);
		if (named.size() == 1)
			candidates = std::move(named);
	}
	if (candidates.size() != 1)
	{
		std::string message = candidates.empty() ? "No match. Scan another folder or use Relink source." :
			"Multiple matches. Use Relink source to choose one.";
		for (const auto& candidate : candidates)
			message += "\n" + candidate;
		wi::helper::messageBox(message, "Recover prefab");
		return;
	}
	if (ConfirmFile("Relink the selected instance and retain overrides?\n" + missing + "\n\nFound: " + candidates.front()) &&
		editor->ReplacePrefabs({root}, candidates.front(), true))
		Show(candidates.front(), root);
}

void PrefabLibraryWindow::Show(const std::string& file, Entity root, bool inspect)
{
	editor->contentBrowserWnd.SetVisible(false);
	instance = root;
	tab = editor->GetCurrentEditorScene().id;
	overrides = inspect;
	current = Path(file);
	filter.clear();
	search.SetValue("");
	onlyFavorites = false;
	categories.SetSelectedWithoutCallback(0);
	Scan();
	if (current.empty() && !paths.empty())
		current = paths.front();
	SetSize(XMFLOAT2(std::min(1020.f, editor->GetLogicalWidth() - 20), std::min(640.f, editor->GetLogicalHeight() - 44)));
	SetPos(XMFLOAT2((editor->GetLogicalWidth() - GetSize().x) * .5f, (editor->GetLogicalHeight() - GetSize().y) * .5f + 12));
	SetVisible(true);
	SetEnabled(true);
	Activate();
	SelectFile(current);
	Filter();
}

void PrefabLibraryWindow::SelectFile(const std::string& file)
{
	current = file;
	model.reset();
	preview.SetImage(wi::Resource{});
	preview.SetColor(wi::Color(37, 49, 67));
	preview.SetText(ICON_FA_CUBE);
	dirty = false;
	yaw = 0;
	zoom = 1;
	const bool found = assets.count(current) != 0;
	Asset asset;
	if (found)
		asset = assets.at(current);
	category.SetValue(asset.category);
	tags.SetValue(asset.tags);
	favorite.SetText(asset.favorite ? "* Starred" : "Favorite");
	base.SetEnabled(!asset.base.empty());
	open.SetEnabled(found);
	place.SetEnabled(found);
	category.SetEnabled(found);
	tags.SetEnabled(found);
	favorite.SetEnabled(found);
	independent.SetEnabled(!asset.base.empty());
	rebase.SetEnabled(!asset.base.empty() && !pinned.empty() && pinned != current);
	compare.SetEnabled(found && !pinned.empty() && pinned != current);
	pin.SetEnabled(found);
	references.SetEnabled(found);
	pin.SetText(found && current == pinned ? "Unpin" : "Pin for compare");
	pin.SetTooltip(pinned.empty() ? "Pin this asset, then select another variant to compare or rebase." : pinned);
	std::string trail = AssetName(current);
	std::set<std::string> visited = {current};
	for (auto parent = asset.base; !parent.empty() && visited.insert(parent).second;)
	{
		trail = AssetName(parent) + "   >   " + trail;
		if (!assets.count(parent))
			break;
		parent = assets.at(parent).base;
	}
	title.SetText(current.empty() ? "No matching prefabs" :
		(!found ? "Missing" : asset.base.empty() ? "Base prefab" : "Variant") + std::string("    /    ") + trail);
	title.SetTooltip(trail + "\n" + current);
	status.SetText(pinned.empty() ? "Pin a prefab and select another to compare or rebase." : "Pinned: " + AssetName(pinned));
	stats.SetText("");
	stats.SetTooltip("Triangle count across unique mesh buffers and LODs. Estimated GPU bytes for mesh buffers and unique texture data.");
	if (found)
	{
		Resolver resolver;
		auto scene = std::make_shared<Scene>();
		const Entity id = resolver.Load(current, *scene);
		if (id)
		{
			model = scene;
			dirty = true;
			size_t triangles = 0, memory = 0;
			std::set<std::string> textures;
			for (size_t i = 0; i < scene->meshes.GetCount(); ++i)
			{
				const auto& mesh = scene->meshes[i];
				triangles += mesh.indices.size() / 3;
				memory += mesh.generalBuffer.GetDesc().size;
			}
			for (size_t i = 0; i < scene->materials.GetCount(); ++i)
				for (const auto& map : scene->materials[i].textures)
					if (map.GetGPUResource() && textures.insert(map.name).second)
						memory += wi::graphics::ComputeTextureMemorySizeInBytes(map.resource.GetTexture().GetDesc());
			stats.SetText(std::to_string(triangles) + " triangles    " + std::to_string(scene->materials.GetCount()) +
				" materials    " + std::to_string(textures.size()) + " textures\nGPU est. " +
				wi::helper::GetMemorySizeText(memory) + "   Disk " + wi::helper::GetMemorySizeText(wi::helper::FileSize(current)));
		}
		else
			status.SetText(resolver.watch.error);
	}
	ShowDetails();
}

void PrefabLibraryWindow::ShowDetails()
{
	details.ClearItems();
	fields.clear();
	Changes changes;
	Json before;
	auto show = [&](Scene& scene, Entity id, const std::string& baseline) {
		Tree index(scene, id);
		before = Json::parse(baseline, nullptr, false);
		if (!Diff(scene, index, baseline, changes))
		{
			details.AddItem("No compatible baseline.");
			return;
		}
		for (const auto& c : changes)
		{
			const auto it = index.nodes.find(c.key);
			const auto* name = it == index.nodes.end() ? nullptr : scene.names.GetComponent(it->second);
			const auto old = before.contains(c.key) && before[c.key].contains(c.field) ?
				DisplayValue(before[c.key][c.field]) : "";
			wi::gui::TreeList::Item row;
			row.name = "|  " + (name ? name->name : c.key) + " / " + c.field;
			if (!old.empty())
				row.name += "    " + old + "  ->  " + DisplayValue(c.value);
			row.textColor = wi::Color(107,211,255);
			row.userdata = fields.size();
			row.selected = fields.empty();
			fields.push_back(c.ID());
			details.AddItem(row);
		}
		if (changes.empty())
			details.AddItem("No differences");
	};
	if (overrides)
	{
		auto& scene = editor->GetCurrentScene();
		const auto* link = Link(scene, instance);
		if (link)
		{
			const auto baseline = link->baseline;
			show(scene, instance, baseline);
		}
		details.SetText("Overrides   /   Source  ->  Local");
		return;
	}
	details.SetText("Variant overrides    /    Base  ->  Variant");
	if (!model)
		return;
	auto id = AssetRoot(*model);
	const auto* link = Link(*model, id);
	if (link)
		show(*model, id, link->baseline);
	else
	{
		details.SetText("Components");
		details.AddItem(assets.at(current).components);
	}
}

void PrefabLibraryWindow::Action(const std::string& command)
{
	if (command == "base")
	{
		Asset info;
		if (ReadAssetIndex(current, info) && !info.base.empty())
		{
			SetVisible(false);
			editor->OpenPrefabSource(info.base);
		}
		else
			editor->PostSaveText("This prefab has no base. Open the source instead.");
		return;
	}
	if (command == "folder" || command == "refresh")
	{
		if (command == "folder")
		{
			auto dir = wi::helper::FolderDialog("Select a trusted scene folder");
			if (dir.empty())
				return;
			folder = Path(dir);
			current.clear();
		}
		Scan();
		if (!assets.count(current) && !paths.empty())
			current = paths.front();
		SelectFile(current);
		Filter();
		return;
	}
	if (command == "library")
	{
		Show(current, instance);
		return;
	}
	if (command == "recover")
	{
		Recover(instance);
		return;
	}
	if (command == "open" || command == "place")
	{
		SetVisible(false);
		if (command == "open")
			editor->OpenPrefabSource(current);
		else
			editor->BeginPrefabPlacement(current, false);
		return;
	}
	if (command == "references")
	{
		details.ClearItems();
		auto files = References(current);
		details.SetText("Affected scenes and prefabs (" + std::to_string(files.size()) + ")");
		for (const auto& file : files)
			details.AddItem(file);
		if (files.empty())
			details.AddItem("No references in the scanned folders or open tabs.");
		return;
	}
	if (command == "pin")
	{
		pinned = pinned == current ? "" : current;
		SelectFile(current);
		return;
	}
	if (command == "compare" && model)
	{
		Resolver resolver;
		Scene first;
		auto id = resolver.Load(pinned, first);
		if (!id)
		{
			status.SetText(resolver.watch.error);
			return;
		}
		details.ClearItems();
		details.SetText(AssetName(pinned) + "  ->  " + AssetName(current));
		Tree initial(first, id), next(*model, AssetRoot(*model));
		Changes changes;
		auto baseline = Capture(first, initial);
		const auto now = Capture(*model, next);
		if (Diff(*model, next, Snapshot(first, initial, resolver.watch), changes))
		{
			for (const auto& c : changes)
			{
				const auto name = now.contains(c.key) ? now[c.key].value("Name", c.key) : baseline[c.key].value("Name", c.key);
				std::string text = name + " / " + c.field;
				if (baseline.contains(c.key) && baseline[c.key].contains(c.field))
					text += "   " + DisplayValue(baseline[c.key][c.field]) + " -> " + DisplayValue(c.value);
				details.AddItem(text);
			}
			if (changes.empty())
				details.AddItem("No differences");
		}
		return;
	}
	auto impact = [&](const std::string& path) {
		std::string text = "\n\nAffected in scanned folders and open tabs:";
		const auto files = References(path);
		if (files.empty())
			text += " none found";
		for (size_t i = 0; i < std::min<size_t>(8, files.size()); ++i)
			text += "\n" + files[i];
		if (files.size() > 8)
			text += "\n... and " + std::to_string(files.size() - 8) + " more";
		return text + "\nScene undo cannot undo file writes.";
	};
	if (command == "rebase" || command == "independent")
	{
		const bool detach = command == "independent";
		if (!detach && pinned.empty())
			return;
		if (!ConfirmFile((detach ? "Make independent and keep nested links?\n" : "Rebase onto " + pinned + "?\n") + current + impact(current)))
			return;
		if (!Rewrite(current, detach ? "" : pinned))
		{
			status.SetText("Cancelled. Check open tabs, incompatible overrides or cycles.");
			return;
		}
		editor->prefabTimer = 0;
		Scan();
		SelectFile(current);
		return;
	}
	if (!overrides || tab != editor->GetCurrentEditorScene().id)
		return;
	const auto* node = Link(editor->GetCurrentScene(), instance);
	if (!node || Path(node->source) != current)
		return;
	std::string field;
	for (int i = 0; i < details.GetItemCount() && i < (int)fields.size(); ++i)
		if (details.GetItem(i).selected)
			field = fields[i];
	if (command == "copy" || command == "all" || command == "paste")
	{
		const bool copying = command != "paste";
		if (command == "copy" && field.empty())
			return;
		const bool ok = Transfer(instance, command == "all" ? "" : field, copying);
		status.SetText(!ok ? "No compatible overrides. Nothing changed." : copying ? "Copied. Select the destination and open Overrides." : "Pasted to selected instances. Undo restores them.");
		ShowDetails();
		return;
	}
	if (field.empty())
		return;
	if (command != "promote" && command != "apply" && command != "revert")
		return;
	const auto parent = assets.count(current) ? assets.at(current).base : "";
	const bool toBase = command == "promote";
	if (toBase && parent.empty())
		return;
	const auto& target = toBase ? parent : current;
	if (command != "revert" && (!assets.count(target) || assets.at(target).stamp != Stamp(target)))
	{
		status.SetText("The asset changed on disk. Reopen Overrides before applying.");
		return;
	}
	if (command != "revert" && !ConfirmFile("Apply " + field.substr(field.find(':') + 1) + " to\n" + target + "?" + impact(target)))
		return;
	const bool ok = toBase ? ApplyBase(instance, field) : editor->EditPrefab(instance,
		command == "revert" ? EditorComponent::PrefabAction::Revert : EditorComponent::PrefabAction::Apply, field);
	if (ok)
	{
		Scan();
		SelectFile(current);
		editor->prefabTimer = 0;
	}
	status.SetText(ok ? "Updated." : "Check open sources, conflicting fields or missing targets.");
}

void PrefabLibraryWindow::Create(EditorComponent* owner)
{
	editor = owner;
	wi::gui::Window::Create("Prefab library", WindowControls::MOVE | WindowControls::CLOSE | WindowControls::RESIZE);
	auto button = [&](wi::gui::Button& control, const char* text, std::string command) {
		control.Create(text);
		control.SetLocalizationEnabled(false);
		control.OnClick([this, command](wi::gui::EventArgs) {
			wi::eventhandler::Subscribe_Once(wi::eventhandler::EVENT_THREAD_SAFE_POINT, [this, command](uint64_t) {
				if (IsVisible() && editor->GetCurrentEditorScene().id == tab)
					Action(command);
			});
		});
		AddWidget(&control);
	};
	button(browse, "Scan folder...", "folder");
	button(refresh, "Refresh", "refresh");
	button(open, "Edit source", "open");
	button(place, "Place", "place");
	button(base, "Open base", "base");
	button(pin, "Pin for compare", "pin");
	button(compare, "Compare", "compare");
	button(independent, "Make independent", "independent");
	button(rebase, "Rebase to pinned", "rebase");
	button(references, "Find references", "references");
	button(recover, "Find missing source", "recover");
	button(apply, "Apply to source", "apply");
	button(revert, "Revert property", "revert");
	button(promote, "Apply to base", "promote");
	button(copy, "Copy property", "copy");
	button(all, "Copy all", "all");
	button(paste, "Paste to selected", "paste");
	button(library, "Browse library", "library");
	for (auto* label : {&title, &stats, &status, &categoryLabel, &tagsLabel})
	{
		label->Create("");
		label->margin_left = 6;
		label->margin_top = 4;
		AddWidget(label);
	}
	categoryLabel.SetText("Category");
	tagsLabel.SetText("Tags");
	for (auto* input : {&search, &category, &tags})
	{
		input->Create("");
		input->SetCancelInputEnabled(false);
		AddWidget(input);
	}
	search.SetDescription(ICON_SEARCH "  ");
	search.SetTooltip("Search names, categories, tags or components (e.g. light, mesh)");
	search.OnInput([this](wi::gui::EventArgs args) { filter = args.sValue; Filter(); });
	for (auto* input : {&category, &tags})
	{
		input->SetTooltip("Press Enter to save locally");
		input->OnInputAccepted([this](wi::gui::EventArgs) {
			wi::eventhandler::Subscribe_Once(wi::eventhandler::EVENT_THREAD_SAFE_POINT, [this](uint64_t) { SaveMetadata(); });
		});
	}
	categories.Create("");
	categories.SetFixedDropWidth(200);
	categories.OnSelect([this](wi::gui::EventArgs) { Filter(); });
	AddWidget(&categories);
	favorite.Create("Favorite");
	favorite.OnClick([this](wi::gui::EventArgs) {
		if (assets.count(current))
		{
			auto& asset = assets.at(current);
			asset.favorite = !asset.favorite;
			SaveMetadata();
		}
	});
	AddWidget(&favorite);
	favorites.Create("Favorites");
	favorites.OnClick([this](wi::gui::EventArgs) { onlyFavorites = !onlyFavorites; Filter(); });
	AddWidget(&favorites);
	tree.Create("Inheritance");
	tree.OnSelect([this](wi::gui::EventArgs args) {
		if (args.iValue < 0 || args.userdata >= paths.size())
			return;
		auto file = paths[args.userdata];
		wi::eventhandler::Subscribe_Once(wi::eventhandler::EVENT_THREAD_SAFE_POINT, [this, file](uint64_t) {
			if (IsVisible() && !overrides && std::find(paths.begin(), paths.end(), file) != paths.end())
				SelectFile(file);
		});
	});
	tree.OnDoubleClick([this](wi::gui::EventArgs args) {
		if (args.iValue < 0 || args.userdata >= paths.size())
			return;
		auto file = paths[args.userdata];
		wi::eventhandler::Subscribe_Once(wi::eventhandler::EVENT_THREAD_SAFE_POINT, [this, file](uint64_t) {
			SetVisible(false);
			editor->OpenPrefabSource(file);
		});
	});
	AddWidget(&tree);
	details.Create("Overrides");
	details.SetTooltip("Right-click an override to apply or revert it");
	AddWidget(&details);
	preview.Create(ICON_FA_CUBE);
	preview.SetTooltip("Drag to orbit. Scroll to zoom. Right-click to reset.");
	preview.OnDrag([this](wi::gui::EventArgs args) {
		if (args.deltaPos.x != 0)
		{
			yaw += args.deltaPos.x * .012f;
			dirty = true;
		}
	});
	preview.OnRightClick([this](wi::gui::EventArgs) { zoom = 1; yaw = 0; dirty = true; });
	AddWidget(&preview);
	reset.Create("Reset view");
	reset.OnClick([this](wi::gui::EventArgs) { zoom = 1; yaw = 0; dirty = true; });
	AddWidget(&reset);
	OnClose([this](wi::gui::EventArgs) { model.reset(); preview.SetImage(wi::Resource{}); });
	SetVisible(false);
}

void PrefabLibraryWindow::ResizeLayout()
{
	wi::gui::Window::ResizeLayout();
	const float w = std::max(810.f, GetWidgetAreaSize().x) - 20;
	const float h = std::max(525.f, GetWidgetAreaSize().y - control_size) - 24;
	const float left = w * .30f;
	const float x = left + 20, right = w - left - 10;
	auto box = [](wi::gui::Widget& widget, float x, float y, float width, float height = 25) {
		widget.SetPos(XMFLOAT2(x, y));
		widget.SetSize(XMFLOAT2(width, height));
	};
	auto row = [&](float start, float y, float width, std::initializer_list<wi::gui::Widget*> widgets) {
		const float step = (width + 5) / widgets.size();
		for (auto* widget : widgets)
		{
			box(*widget, start, y, step - 5);
			start += step;
		}
	};
	for (wi::gui::Widget* control : std::initializer_list<wi::gui::Widget*>{&search, &categories, &favorites, &tree,
		&browse, &refresh, &categoryLabel, &tagsLabel, &category, &tags, &favorite, &pin, &compare, &rebase, &independent, &references, &place})
		control->SetVisible(!overrides);
	for (wi::gui::Widget* control : std::initializer_list<wi::gui::Widget*>{&apply, &revert, &promote, &copy, &paste, &all, &library})
		control->SetVisible(overrides);
	const auto* source = instance ? Link(editor->GetCurrentScene(), instance) : nullptr;
	const bool missing = source && !assets.count(Path(source->source));
	recover.SetVisible(missing);
	if (missing)
		box(recover, 10, h - 50, left);
	box(status, 10, h - 17, w, 27);
	if (overrides)
	{
		box(title, 10, 8, w);
		box(preview, 10, 42, left, left * .5f);
		box(stats, 10, 50 + left * .5f, left, 65);
		row(10, 124 + left * .5f, left, {&reset, &library});
		row(10, 156 + left * .5f, left, {&open, &base});
		box(details, x, 42, right, h - 130);
		row(x, h - 80, right, {&apply, &promote, &revert});
		row(x, h - 49, right, {&copy, &all, &paste});
		const auto it = assets.find(current);
		const bool variant = it != assets.end() && !it->second.base.empty();
		apply.SetText(variant ? "Apply to variant" : "Apply to source");
		apply.SetEnabled(!fields.empty() && !missing);
		promote.SetEnabled(!fields.empty() && variant);
		revert.SetEnabled(!fields.empty() && !missing);
		all.SetEnabled(!fields.empty());
		copy.SetEnabled(!fields.empty());
		paste.SetEnabled(clipboard != nullptr);
		return;
	}
	box(search, 32, 8, left - 22);
	row(10, 39, left, {&categories, &favorites});
	box(tree, 10, 71, left, h - (missing ? 158 : 126));
	row(10, h - (missing ? 81 : 49), left, {&browse, &refresh});
	box(title, x, 8, right - 110);
	box(favorite, x + right - 104, 8, 104);
	const float image = right * .53f;
	const float info = x + image + 10, side = right - image - 10;
	box(preview, x, 42, image, image * .5f);
	box(stats, info, 42, side, 70);
	box(categoryLabel, info, 119, 76);
	box(category, info + 80, 119, side - 80);
	box(tagsLabel, info, 150, 76);
	box(tags, info + 80, 150, side - 80);
	const float y = std::max(183.f, image * .5f + 49);
	row(x, y, right, {&open, &base, &place, &reset});
	row(x, y + 32, right, {&references, &pin, &compare, &rebase, &independent});
	box(details, x, y + 67, right, std::max(85.f, h - y - 92));
}

void PrefabLibraryWindow::Update(const wi::Canvas& canvas, float dt)
{
	wi::gui::Window::Update(canvas, dt);
	if (!IsVisible() || IsCollapsed())
		return;
	if (tab != editor->GetCurrentEditorScene().id)
	{
		SetVisible(false);
		model.reset();
		return;
	}
	const auto pointer = wi::input::GetPointer();
	if (pointer.z && preview.hitBox.intersects(XMFLOAT2(pointer.x, pointer.y)))
	{
		zoom = std::clamp(zoom + pointer.z * .10f, .4f, 2.4f);
		dirty = true;
	}
	if (dirty && model)
	{
		dirty = false;
		wi::eventhandler::Subscribe_Once(wi::eventhandler::EVENT_THREAD_SAFE_POINT, [this](uint64_t) {
			if (!IsVisible() || !model)
				return;
			auto texture = editor->RenderPrefabThumbnail(*model, true, yaw, zoom);
			if (texture.IsValid())
			{
				wi::Resource image;
				image.SetTexture(texture);
				preview.SetImage(image);
				preview.SetColor(wi::Color::White());
				preview.SetText("");
			}
		});
	}
	const int hovered = details.Hovered();
	if (overrides && hovered >= 0 && hovered < (int)fields.size() && wi::input::Press(wi::input::MOUSE_BUTTON_RIGHT))
	{
		details.ClearSelection();
		details.Select(hovered);
		wi::eventhandler::Subscribe_Once(wi::eventhandler::EVENT_THREAD_SAFE_POINT, [this, hovered](uint64_t) {
			if (!IsVisible() || !overrides || hovered >= details.GetItemCount() || tab != editor->GetCurrentEditorScene().id)
				return;
			const auto answer = wi::helper::messageBoxCustom(details.GetItem(hovered).name +
				"\n\nYes: apply to the linked source\nNo: revert this property\nCancel: leave unchanged", "Override actions", "YesNoCancel");
			if (answer == wi::helper::MessageBoxResult::Yes)
				Action("apply");
			else if (answer == wi::helper::MessageBoxResult::No)
				Action("revert");
		});
	}
}
