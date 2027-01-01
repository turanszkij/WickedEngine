// Editor-only operations on resolved prefab assets. Included by Prefab.cpp.
void EditorComponent::SelectPrefabInstances(Entity root)
{
	const auto& scene = GetCurrentScene();
	const auto* link = Link(scene, root);
	if (!link)
		return;
	auto& archive = AdvanceHistory(true);
	archive << HISTORYOP_SELECTION;
	RecordSelection(archive);
	ClearSelected();
	for (size_t i = 0; i < scene.prefabs.GetCount(); ++i)
	{
		if (scene.prefabs[i].source == link->source)
			AddSelected(scene.prefabs.GetEntity(i), false);
	}
	RecordSelection(archive);
	componentsWnd.RefreshEntityTree();
}

bool EditorComponent::ReplacePrefabs(const wi::vector<Entity>& roots, const std::string& file, bool preserve)
{
	const auto path = Path(file);
	auto& tab = GetCurrentEditorScene();
	Scene& scene = tab.scene;
	if (roots.empty() || !IsPrefabFile(path))
		return false;
	Resolver resolver;
	resolver.watch.source = path;
	Scene source;
	const Entity original = resolver.Load(path, source);
	if (!original || resolver.watch.files.count(Path(tab.path)))
	{
		PostSaveText(original ? "Cannot introduce a circular prefab reference." : resolver.watch.error);
		return false;
	}

	// Reject overlapping subtrees and stage the whole batch before touching the scene.
	wi::unordered_set<Entity> ids;
	for (Entity id : roots)
		if (!Link(scene, id) || !scene.transforms.Contains(id) || !ids.insert(id).second)
			return false;
	Scene staged;
	for (Entity id : roots)
	{
		for (Entity p = Parent(scene, id); p; p = Parent(scene, p))
		{
			if (ids.count(p))
			{
				PostSaveText("Select either the outer or the inner prefab.");
				return false;
			}
		}
		Scene replacement;
		if (!resolver.Build(scene, id, source, original, replacement,
			preserve ? PrefabAction::Reload : PrefabAction::Revert, ""))
		{
			PostSaveText("Replacement cancelled: ", resolver.watch.error);
			return false;
		}
		replacement.prefabs.GetComponent(id)->source = path;
		staged.Merge(replacement);
	}
	if (Changed(resolver.watch))
		return false;
	auto& history = AdvanceHistory();
	history << HISTORYOP_COMPONENT_DATA;
	RecordEntity(history, roots);
	for (Entity root : roots)
	{
		scene.Entity_Remove(root);
		tab.prefabWatches[root] = resolver.watch;
	}
	scene.Merge(staged);
	RecordEntity(history, roots);
	ClearSelected();
	for (Entity id : roots)
		AddSelected(id, false);
	componentsWnd.RefreshEntityTree();
	PostSaveText("Updated instances: ", std::to_string(roots.size()), 1);
	return true;
}

void EditorComponent::ChooseReplacement(Entity root, bool relink)
{
	const auto tab = GetCurrentEditorScene().id;
	wi::vector<Entity> roots = { root };
	if (!relink)
	{
		for (const auto& item : translator.selected)
		{
			const Entity id = PrefabRoot(item.entity);
			if (id && std::find(roots.begin(), roots.end(), id) == roots.end())
				roots.push_back(id);
		}
	}
	wi::helper::FileDialogParams params;
	params.type = wi::helper::FileDialogParams::OPEN;
	params.description = "Choose a .prefab.wiscene file";
	params.extensions.push_back("wiscene");
	wi::helper::FileDialog(params, [this, tab, roots, relink](const std::string& file) {
		wi::eventhandler::Subscribe_Once(wi::eventhandler::EVENT_THREAD_SAFE_POINT, [this, tab, roots, relink, file](uint64_t) {
			if (GetCurrentEditorScene().id != tab || file.empty())
				return;
			if (!IsPrefabFile(file))
			{
				PostSaveText("Choose a .prefab.wiscene file.");
				return;
			}
			bool preserve = true;
			if (!relink)
			{
				const auto answer = wi::helper::messageBoxCustom(
					"Replace " + std::to_string(roots.size()) + " instance(s) with " + wi::helper::GetFileNameFromPath(file) +
					"?\nYes: keep overrides or cancel on conflict.\nNo: discard local edits.\nPlacement is preserved in both cases.",
					"Replace prefabs", "YesNoCancel");
				if (answer != wi::helper::MessageBoxResult::Yes && answer != wi::helper::MessageBoxResult::No)
					return;
				preserve = answer == wi::helper::MessageBoxResult::Yes;
			}
			ReplacePrefabs(roots, file, preserve);
			prefabTimer = 0;
		});
	});
}

void EditorComponent::OpenPrefabSource(const std::string& filename)
{
	const std::string path = Path(filename);
	if (!IsPrefabFile(path) || !wi::helper::FileExists(path))
	{
		PostSaveText("Missing source. Use Relink to choose a new location.");
		return;
	}
	for (int i = 0; i < (int)scenes.size(); ++i)
	{
		if (Path(scenes[i]->path) == path)
		{
			SetCurrentScene(i);
			return;
		}
	}
	auto trail = GetCurrentEditorScene().prefabBreadcrumbs;
	trail.push_back(GetCurrentEditorScene().id);
	NewScene();
	GetCurrentEditorScene().prefabBreadcrumbs = std::move(trail);
	Open(path);
}

void EditorComponent::UpdatePrefabTools(float dt)
{
	if (scenes.empty())
		return;
	auto& tab = GetCurrentEditorScene();
	if (!IsPrefabFile(tab.path))
		return;
	auto& trail = componentsWnd.prefabTrail;
	if (trail.GetState() != wi::gui::ACTIVE)
	{
		trail.ClearItems();
		for (auto id : tab.prefabBreadcrumbs)
		{
			if (auto* ancestor = FindEditorSceneByID(id))
				trail.AddItem(ancestor->path.empty() ? "Untitled scene" : wi::helper::GetFileNameFromPath(ancestor->path), id);
		}
		trail.AddItem("Editing: " + wi::helper::GetFileNameFromPath(tab.path), tab.id);
		trail.SetSelectedWithoutCallback((int)trail.GetItemCount() - 1);
	}
	if (!tab.prefabEditStamp)
		tab.prefabEditStamp = Stamp(tab.path);
	if (!tab.prefabAutoSave || !tab.has_unsaved_changes || save_in_progress)
		return;
	if (tab.historyPos != tab.prefabEditHistory || GetGUI().IsTyping() ||
		translator.IsInteracting() || wi::input::Down(wi::input::MOUSE_BUTTON_LEFT))
	{
		tab.prefabEditHistory = tab.historyPos;
		tab.prefabSaveDelay = 2;
		return;
	}
	tab.prefabSaveDelay -= dt;
	if (tab.prefabSaveDelay > 0)
		return;
	if (!tab.prefabEditStamp || tab.prefabEditStamp != Stamp(tab.path))
	{
		tab.prefabAutoSave = false;
		PostSaveText("Auto save paused. The source changed on disk.");
		return;
	}
	Save(tab.path);
	if (tab.has_unsaved_changes)
		tab.prefabAutoSave = false;
}

void EditorComponent::ShowPrefabDependencies(Entity root)
{
	const auto& scene = GetCurrentScene();
	const auto* link = Link(scene, root);
	if (!link)
		return;
	std::map<std::string, size_t> counts;
	scene.ForEachChild(root, [&](Entity child) {
		if (const auto* nested = Link(scene, child))
			++counts[nested->source];
	});
	const auto& watches = GetCurrentEditorScene().prefabWatches;
	const auto it = watches.find(root);
	if (it != watches.end())
		for (const auto& entry : it->second.files)
			if (entry.first != link->source)
				counts.try_emplace(entry.first, 0);
	std::string message = link->source + "\n";
	for (const auto& [file, count] : counts)
	{
		message += "\n" + (count ? std::to_string(count) + " x " : "Inherited: ") + file;
		if (Stamp(file) == 0)
			message += " (missing)";
	}
	if (counts.empty())
		message += "\nNo nested assets or base variants.";
	wi::helper::messageBox(message, "Prefab dependencies");
}

bool EditorComponent::SetPrefabParameter(Entity id, const std::string& field, float value, bool toggleExposure)
{
	Scene& scene = GetCurrentScene();
	auto* node = scene.prefabs.GetComponent(id);
	if (!node || !std::isfinite(value))
		return false;
	auto it = std::find(node->exposed.begin(), node->exposed.end(), field);
	if (!IsPrefabFile(GetCurrentEditorScene().path) && (toggleExposure || it == node->exposed.end()))
		return false;
	bool edited = false;
	Properties(scene, id, !Parent(scene, id), [&](const char* name, auto& target) {
		if constexpr (std::is_same_v<std::decay_t<decltype(target)>, float>)
		{
			if (field != name || (!toggleExposure && value == target))
				return false;
			auto& history = AdvanceHistory();
			history << HISTORYOP_COMPONENT_DATA;
			RecordEntity(history, id);
			if (toggleExposure)
			{
				if (it == node->exposed.end())
					node->exposed.push_back(field);
				else
					node->exposed.erase(it);
			}
			else
			{
				target = value;
				if (auto* t = scene.transforms.GetComponent(id)) t->SetDirty();
				if (auto* m = scene.materials.GetComponent(id)) m->SetDirty();
				if (auto* c = scene.cameras.GetComponent(id)) c->SetDirty();
			}
			RecordEntity(history, id);
			edited = true;
		}
		return false;
	});
	prefabTimer = 0;
	return edited;
}

void EditorComponent::UpdatePrefabParameters()
{
	auto& ui = componentsWnd;
	auto& menu = ui.prefabParameters;
	if (menu.GetState() == wi::gui::ACTIVE || ui.prefabValue.GetState() == wi::gui::ACTIVE)
		return;
	const size_t index = (size_t)menu.GetSelected();
	const auto old = index < ui.parameters.size() ? ui.parameters[index] : ComponentsWindow::Parameter{};
	menu.ClearItems();
	ui.parameters.clear();
	if (translator.selected.empty())
		return;
	Scene& scene = GetCurrentScene();
	const bool editing = IsPrefabFile(GetCurrentEditorScene().path);
	const Entity root = editing ? translator.selected.back().entity : ui.prefabRoot;
	if (!root)
		return;
	auto collect = [&](Entity id) {
		const auto* node = scene.prefabs.GetComponent(id);
		if (!node || (!editing && node->exposed.empty()))
			return;
		Properties(scene, id, id == root && !editing, [&](const char* name, auto& field) {
			if constexpr (std::is_same_v<std::decay_t<decltype(field)>, float>)
			{
				const bool exposed = std::find(node->exposed.begin(), node->exposed.end(), name) != node->exposed.end();
				if (!editing && !exposed)
					return false;
				const auto* label = scene.names.GetComponent(id);
				menu.AddItem(editing || !label ? std::string(name) : label->name + " / " + name);
				if (old.id == id && old.field == name)
					menu.SetSelectedWithoutCallback((int)ui.parameters.size());
				ui.parameters.push_back({ id, name, field, exposed });
			}
			return false;
		});
	};
	collect(root);
	if (!editing)
		scene.ForEachChild(root, collect);
	if (!ui.parameters.empty())
		menu.SetSelected(menu.GetSelected());
}

void EditorComponent::BeginPrefabPlacement(const std::string& file, bool dragging)
{
	if (paintToolWnd.GetMode() != PaintToolWindow::MODE::MODE_DISABLED)
	{
		PostSaveText("Disable the paint tool before placing a prefab.");
		return;
	}
	pendingPrefab = file;
	prefabDragging = dragging;
	prefabYaw = 0;
	PreloadPrefab(file);
	contentBrowserWnd.SetVisible(false);
}

void EditorComponent::PreviewPrefab(const wi::primitive::Ray& ray, bool commit)
{
	auto it = prefabCache.find(Path(pendingPrefab));
	if (it == prefabCache.end())
	{
		PreloadPrefab(pendingPrefab);
		it = prefabCache.find(Path(pendingPrefab));
		if (it == prefabCache.end())
			return;
	}
	auto& entry = *it->second;
	if (!commit && wi::jobsystem::IsBusy(entry.loading))
		return;
	wi::jobsystem::Wait(entry.loading);
	if (!entry.root || Changed(entry.watch))
	{
		if (!entry.root)
		{
			PostSaveText(entry.watch.error);
			pendingPrefab.clear();
		}
		else
			PreloadPrefab(pendingPrefab);
		return;
	}

	const auto hit = wi::scene::Pick(ray, wi::enums::FILTER_OBJECT_ALL, ~0u, GetCurrentScene());
	XMVECTOR normal = XMVectorSet(0, 1, 0, 0);
	XMVECTOR point;
	if (hit.entity)
	{
		point = XMLoadFloat3(&hit.position);
		if (XMVectorGetX(XMVector3LengthSq(XMLoadFloat3(&hit.normal))) > FLT_EPSILON)
			normal = XMVector3Normalize(XMLoadFloat3(&hit.normal));
	}
	else
	{
		if (std::abs(ray.direction.y) < FLT_EPSILON || -ray.origin.y / ray.direction.y <= 0)
		{
			if (commit)
				PostSaveText("Aim at a surface or the ground plane.");
			return;
		}
		point = XMLoadFloat3(&ray.origin) - XMLoadFloat3(&ray.direction) * (ray.origin.y / ray.direction.y);
	}
	if (prefabGrid && translator.translate_snap > 0)
	{
		const float unit = translator.translate_snap;
		const auto snapped = XMVectorRound(point / unit) * unit;
		point = snapped - normal * XMVectorGetX(XMVector3Dot(snapped - point, normal));
	}

	const auto up = XMVectorSet(0, 1, 0, 0);
	XMMATRIX rotation = XMMatrixRotationY(prefabYaw);
	if (prefabAlign)
	{
		const float dot = std::clamp(XMVectorGetX(XMVector3Dot(up, normal)), -1.0f, 1.0f);
		if (dot < -0.99999f)
			rotation *= XMMatrixRotationX(XM_PI);
		else if (dot < 0.99999f)
			rotation *= XMMatrixRotationAxis(XMVector3Cross(up, normal), std::acos(dot));
	}
	auto& scene = entry.scene;
	const auto& rootTransform = *scene.transforms.GetComponent(entry.root);
	const XMMATRIX orientation = XMMatrixRotationQuaternion(XMLoadFloat4(&rootTransform.rotation_local)) * rotation;
	const XMMATRIX world = XMMatrixScalingFromVector(XMLoadFloat3(&rootTransform.scale_local)) * orientation;
	if (!entry.previewReady)
	{
		for (size_t i = 0; i < scene.objects.GetCount(); ++i)
		{
			auto* mesh = scene.meshes.GetComponent(scene.objects[i].meshID);
			if (!mesh || !mesh->aabb.IsValid())
				continue;
			XMMATRIX local = XMMatrixIdentity();
			for (Entity node = scene.objects.GetEntity(i); node && node != entry.root; node = Parent(scene, node))
				if (const auto* t = scene.transforms.GetComponent(node))
					local *= t->GetLocalMatrix();
			entry.bounds = wi::primitive::AABB::Merge(entry.bounds, mesh->aabb.transform(local));
			if (entry.preview.size() + mesh->indices.size() / 3 > 12000 || entry.boxOnly)
			{
				entry.preview.clear();
				entry.boxOnly = true;
				continue;
			}
			for (size_t j = 0; j + 2 < mesh->indices.size(); j += 3)
			{
				const auto a = mesh->indices[j], b = mesh->indices[j + 1], c = mesh->indices[j + 2];
				if (std::max({a, b, c}) >= mesh->vertex_positions.size())
					continue;
				auto& tri = entry.preview.emplace_back();
				XMStoreFloat3(&tri.positionA, XMVector3TransformCoord(XMLoadFloat3(&mesh->vertex_positions[a]), local));
				XMStoreFloat3(&tri.positionB, XMVector3TransformCoord(XMLoadFloat3(&mesh->vertex_positions[b]), local));
				XMStoreFloat3(&tri.positionC, XMVector3TransformCoord(XMLoadFloat3(&mesh->vertex_positions[c]), local));
				tri.colorA = tri.colorB = tri.colorC = XMFLOAT4(0.08f, 0.85f, 1, 0.25f);
			}
		}
		entry.previewReady = true;
	}
	if (prefabBounds && entry.bounds.IsValid())
	{
		float bottom = FLT_MAX;
		for (int i = 0; i < 8; ++i)
		{
			const auto corner = entry.bounds.corner(i);
			bottom = std::min(bottom, XMVectorGetX(XMVector3Dot(XMVector3TransformCoord(XMLoadFloat3(&corner), world), normal)));
		}
		point -= normal * bottom;
	}
	if (commit)
	{
		XMFLOAT3 position;
		XMFLOAT4 q;
		XMStoreFloat3(&position, point);
		XMStoreFloat4(&q, XMQuaternionRotationMatrix(orientation));
		if (PlacePrefab(pendingPrefab, position, &q) &&
			!wi::input::Down(wi::input::KEYBOARD_BUTTON_LSHIFT) && !wi::input::Down(wi::input::KEYBOARD_BUTTON_RSHIFT))
			pendingPrefab.clear();
		return;
	}
	const auto matrix = world * XMMatrixTranslationFromVector(point);
	for (auto tri : entry.preview)
	{
		XMStoreFloat3(&tri.positionA, XMVector3TransformCoord(XMLoadFloat3(&tri.positionA), matrix));
		XMStoreFloat3(&tri.positionB, XMVector3TransformCoord(XMLoadFloat3(&tri.positionB), matrix));
		XMStoreFloat3(&tri.positionC, XMVector3TransformCoord(XMLoadFloat3(&tri.positionC), matrix));
		wi::renderer::DrawTriangle(tri);
	}
	if (entry.bounds.IsValid())
		wi::renderer::DrawBox(entry.bounds.getAsBoxMatrix() * matrix, XMFLOAT4(0.2f, 1, 1, 0.7f));
	else
		wi::renderer::DrawAxis(matrix, 1);
}

bool EditorComponent::BackupPrefabFile(const std::string& path)
{
	if (!wi::helper::FileExists(path))
		return true;
	std::error_code ec;
	const auto temp = fs::u8path(path + "." + std::to_string(NewKey()) + ".tmp");
	if (fs::copy_file(fs::u8path(path), temp, ec))
		fs::rename(temp, fs::u8path(path + ".bak"), ec);
	if (!ec)
		return true;
	fs::remove(temp, ec);
	PostSaveText("Backup failed. Source left untouched.");
	return false;
}
