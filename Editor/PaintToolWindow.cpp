#include "stdafx.h"
#include "PaintToolWindow.h"
#include "shaders/ShaderInterop_Renderer.h"

using namespace wi::ecs;
using namespace wi::scene;
using namespace wi::graphics;
using namespace wi::primitive;

void PaintToolWindow::Create(EditorComponent* _editor)
{
	editor = _editor;

	wi::gui::Window::Create("Paint Tool", wi::gui::Window::WindowControls::CLOSE | wi::gui::Window::WindowControls::RESIZE_RIGHT);
	SetText("Paint Tool " ICON_PAINTTOOL);
	SetSize(XMFLOAT2(300, 800));

	colorPicker.Create("Color", wi::gui::Window::WindowControls::NONE);

	modeComboBox.Create("Mode: ");
	modeComboBox.SetTooltip("Choose paint tool mode");
	modeComboBox.AddItem(ICON_DISABLED " Disabled", MODE_DISABLED);
	modeComboBox.AddItem(ICON_MATERIAL " Texture", MODE_TEXTURE);
	modeComboBox.AddItem(ICON_MESH " Vertexcolor", MODE_VERTEXCOLOR);
	modeComboBox.AddItem(ICON_TERRAIN " Terrain material", MODE_TERRAIN_MATERIAL);
	modeComboBox.AddItem(ICON_MESH " Sculpting - Add", MODE_SCULPTING_ADD);
	modeComboBox.AddItem(ICON_MESH " Sculpting - Subtract", MODE_SCULPTING_SUBTRACT);
	modeComboBox.AddItem(ICON_SOFTBODY " Softbody - Pinning", MODE_SOFTBODY_PINNING);
	modeComboBox.AddItem(ICON_SOFTBODY " Softbody - Physics", MODE_SOFTBODY_PHYSICS);
	modeComboBox.AddItem(ICON_HAIR " Hairparticle - Add Triangle", MODE_HAIRPARTICLE_ADD_TRIANGLE);
	modeComboBox.AddItem(ICON_HAIR " Hairparticle - Remove Triangle", MODE_HAIRPARTICLE_REMOVE_TRIANGLE);
	modeComboBox.AddItem(ICON_HAIR " Hairparticle - Length (Alpha)", MODE_HAIRPARTICLE_LENGTH);
	modeComboBox.AddItem(ICON_MESH " Wind weight (Alpha)", MODE_WIND);
	modeComboBox.SetSelected(0);
	modeComboBox.OnSelect([this](wi::gui::EventArgs args) {
		switch (args.userdata)
		{
		case MODE_DISABLED:
			infoLabel.SetText("Paint Tool is disabled.");
			break;
		case MODE_TEXTURE:
			infoLabel.SetText("In texture paint mode, you can paint on textures. Brush will be applied in texture space.\nREMEMBER to save texture when finished to save texture file!\nREMEMBER to save scene to retain new texture bindings on materials!");
			break;
		case MODE_TERRAIN_MATERIAL:
			RecreateTerrainMaterialButtons();
			infoLabel.SetText("You can paint terrain material layers. The paintable materials are those which are referenced by the terrain.");
			break;
		case MODE_VERTEXCOLOR:
			infoLabel.SetText("In vertex color mode, you can paint colors on geometry (per vertex). \"Use vertex colors\" will be automatically enabled for the affected materials. If there is no vertexcolors vertex buffer, one will be created with white as default for every vertex.");
			break;
		case MODE_SCULPTING_ADD:
			infoLabel.SetText("In sculpt - ADD mode, you can modify vertex positions by ADD operation along normal vector (average normal of vertices touched by brush).");
			break;
		case MODE_SCULPTING_SUBTRACT:
			infoLabel.SetText("In sculpt - SUBTRACT mode, you can modify vertex positions by SUBTRACT operation along normal vector (average normal of vertices touched by brush).");
			break;
		case MODE_SOFTBODY_PINNING:
			infoLabel.SetText("In soft body pinning mode, the soft body vertices can be pinned down (so they will be fixed and drive physics)");
			break;
		case MODE_SOFTBODY_PHYSICS:
			infoLabel.SetText("In soft body physics mode, the soft body vertices can be unpinned (so they will be simulated by physics)");
			break;
		case MODE_HAIRPARTICLE_ADD_TRIANGLE:
			infoLabel.SetText("In hair particle add triangle mode, you can add triangles to the hair base mesh.\nThis will modify random distribution of hair!");
			break;
		case MODE_HAIRPARTICLE_REMOVE_TRIANGLE:
			infoLabel.SetText("In hair particle remove triangle mode, you can remove triangles from the hair base mesh.\nThis will modify random distribution of hair!");
			break;
		case MODE_HAIRPARTICLE_LENGTH:
			infoLabel.SetText("In hair particle length mode, you can adjust length of hair particles with the colorpicker Alpha channel (A). The Alpha channel is 0-255, but the length will be normalized to 0-1 range.\nThis will NOT modify random distribution of hair!");
			break;
		case MODE_WIND:
			infoLabel.SetText("Paint the wind affection amount onto the vertices. Use the Alpha channel to control the amount.");
			break;
		}

		RefreshRadiusSlider();

	});
	AddWidget(&modeComboBox);

	infoLabel.Create("Paint Tool is disabled.");
	infoLabel.SetColor(wi::Color::Transparent());
	infoLabel.SetFitTextEnabled(true);
	AddWidget(&infoLabel);

	radiusSlider.Create(0.01f, 20.0f, 1, 10000, "Brush Radius: ");
	radiusSlider.SetTooltip("Set the brush radius (in world units for world space, or pixels for screen/texture space)");
	radiusSlider.OnSlide([this](wi::gui::EventArgs args) {
		if (GetMode() == MODE_TEXTURE)
		{
			texture_paint_radius = args.fValue;
		}
		else if (GetMode() == MODE_TERRAIN_MATERIAL)
		{
			terrain_paint_radius = args.fValue;
		}
		else if (IsScreenSpace())
		{
			screen_paint_radius = args.fValue;
		}
		else
		{
			vertex_paint_radius = args.fValue;
		}
	});
	AddWidget(&radiusSlider);

	amountSlider.Create(0, 1, 1, 10000, "Power: ");
	amountSlider.SetTooltip("Set the brush power amount. 0 = minimum affection, 1 = maximum affection");
	AddWidget(&amountSlider);

	smoothnessSlider.Create(0, 2, 1, 10000, "Smoothness: ");
	smoothnessSlider.SetTooltip("Set the brush smoothness. 0 = hard, increase for more smoothness");
	AddWidget(&smoothnessSlider);

	spacingSlider.Create(0, 500, 1, 500, "Spacing: ");
	spacingSlider.SetTooltip("Brush spacing means how much brush movement (in pixels) starts a new stroke. 0 = new stroke every frame, 100 = every 100 pixel movement since last stroke will start a new stroke.");
	AddWidget(&spacingSlider);

	rotationSlider.Create(0, 1, 0, 10000, "Rotation: ");
	rotationSlider.SetTooltip("Brush rotation randomness. This will affect the splat mode brush texture.");
	AddWidget(&rotationSlider);

	stabilizerSlider.Create(1, 15, 2, 14, "Stabilizer: ");
	stabilizerSlider.SetTooltip("The stabilizer generates a small delay between user input and painting, which will be used to compute a smoother paint stroke..");
	if (editor->main->config.GetSection("paint_tool").Has("stabilizer"))
	{
		stabilizerSlider.SetValue((float)editor->main->config.GetSection("paint_tool").GetInt("stabilizer"));
	}
	stabilizerSlider.OnSlide([=](wi::gui::EventArgs args) {
		editor->main->config.GetSection("paint_tool").Set("stabilizer", args.iValue);
		editor->main->config.Commit();
		});
	AddWidget(&stabilizerSlider);

	backfaceCheckBox.Create("Backfaces: ");
	backfaceCheckBox.SetTooltip("Set whether to paint on backfaces of geometry or not");
	if (editor->main->config.GetSection("paint_tool").Has("backfaces"))
	{
		backfaceCheckBox.SetCheck(editor->main->config.GetSection("paint_tool").GetBool("backfaces"));
	}
	backfaceCheckBox.OnClick([=](wi::gui::EventArgs args) {
		editor->main->config.GetSection("paint_tool").Set("backfaces", args.bValue);
		editor->main->config.Commit();
		});
	AddWidget(&backfaceCheckBox);

	wireCheckBox.Create("Wireframe: ");
	wireCheckBox.SetTooltip("Set whether to draw wireframe on top of geometry or not");
	wireCheckBox.SetCheck(false);
	if (editor->main->config.GetSection("paint_tool").Has("wireframe"))
	{
		wireCheckBox.SetCheck(editor->main->config.GetSection("paint_tool").GetBool("wireframe"));
	}
	wireCheckBox.OnClick([=](wi::gui::EventArgs args) {
		editor->main->config.GetSection("paint_tool").Set("wireframe", args.bValue);
		editor->main->config.Commit();
		});
	AddWidget(&wireCheckBox);

	pressureCheckBox.Create("Pressure: ");
	pressureCheckBox.SetTooltip("Set whether to use pressure sensitivity (for example pen tablet)");
	if (editor->main->config.GetSection("paint_tool").Has("pressure"))
	{
		pressureCheckBox.SetCheck(editor->main->config.GetSection("paint_tool").GetBool("pressure"));
	}
	pressureCheckBox.OnClick([=](wi::gui::EventArgs args) {
		editor->main->config.GetSection("paint_tool").Set("pressure", args.bValue);
		editor->main->config.Commit();
		});
	pressureCheckBox.SetCheckText(ICON_PEN);
	AddWidget(&pressureCheckBox);

	alphaCheckBox.Create("Redirect alpha: ");
	alphaCheckBox.SetTooltip("The red color will be redirected to write alpha channel. Alpha value controls the blending like normally.");
	AddWidget(&alphaCheckBox);

	terrainCheckBox.Create("Terrain only: ");
	terrainCheckBox.SetTooltip("Terrain specific sculpting mode.");
	terrainCheckBox.SetCheckText(ICON_TERRAIN);
	AddWidget(&terrainCheckBox);

	axisCombo.Create("Axis Lock: ");
	axisCombo.SetTooltip("You can lock modification to an axis here.");
	axisCombo.AddItem(ICON_DISABLED, (uint64_t)AxisLock::Disabled);
	axisCombo.AddItem("X " ICON_LEFT_RIGHT, (uint64_t)AxisLock::X);
	axisCombo.AddItem("Y " ICON_UP_DOWN, (uint64_t)AxisLock::Y);
	axisCombo.AddItem("Z " ICON_UPRIGHT_DOWNLEFT, (uint64_t)AxisLock::Z);
	AddWidget(&axisCombo);

	spaceComboBox.Create("Paint Space: ");
	spaceComboBox.SetTooltip("Choose whether vertex painting operates in 3D world space or 2D screen space.");
	spaceComboBox.AddItem("World space", (uint64_t)PaintSpace::World);
	spaceComboBox.AddItem("Screen space", (uint64_t)PaintSpace::Screen);
	spaceComboBox.SetSelected(0);
	if (editor->main->config.GetSection("paint_tool").Has("space"))
	{
		spaceComboBox.SetSelectedByUserdata((uint64_t)editor->main->config.GetSection("paint_tool").GetInt("space"));
	}
	spaceComboBox.OnSelect([this](wi::gui::EventArgs args) {
		editor->main->config.GetSection("paint_tool").Set("space", (int)args.userdata);
		editor->main->config.Commit();
		RefreshRadiusSlider();
	});
	AddWidget(&spaceComboBox);

	AddWidget(&colorPicker);

	textureSlotComboBox.Create("Texture Slot: ");
	textureSlotComboBox.SetTooltip("Choose texture slot of the selected material to paint (texture paint mode only)");
	textureSlotComboBox.AddItem("BaseColor (RGBA)", MaterialComponent::BASECOLORMAP);
	textureSlotComboBox.AddItem("Normal (RGB)", MaterialComponent::NORMALMAP);
	textureSlotComboBox.AddItem("SurfaceMap (RGBA)", MaterialComponent::SURFACEMAP);
	textureSlotComboBox.AddItem("DisplacementMap (R)", MaterialComponent::DISPLACEMENTMAP);
	textureSlotComboBox.AddItem("EmissiveMap (RGBA)", MaterialComponent::EMISSIVEMAP);
	textureSlotComboBox.AddItem("OcclusionMap (R)", MaterialComponent::OCCLUSIONMAP);
	textureSlotComboBox.AddItem("TransmissionMap (R)", MaterialComponent::TRANSMISSIONMAP);
	textureSlotComboBox.AddItem("SheenColorMap (R)", MaterialComponent::SHEENCOLORMAP);
	textureSlotComboBox.AddItem("SheenRoughMap (R)", MaterialComponent::SHEENROUGHNESSMAP);
	textureSlotComboBox.AddItem("ClearcoatMap (R)", MaterialComponent::CLEARCOATMAP);
	textureSlotComboBox.AddItem("ClearcoatRoughMap (R)", MaterialComponent::CLEARCOATROUGHNESSMAP);
	textureSlotComboBox.AddItem("ClearcoatNormMap (R)", MaterialComponent::CLEARCOATNORMALMAP);
	textureSlotComboBox.AddItem("SpecularMap (RGBA)", MaterialComponent::SPECULARMAP);
	textureSlotComboBox.AddItem("AnisotropyMap (RG)", MaterialComponent::ANISOTROPYMAP);
	textureSlotComboBox.AddItem("TransparencyMap (R)", MaterialComponent::TRANSPARENCYMAP);
	textureSlotComboBox.SetSelected(0);
	AddWidget(&textureSlotComboBox);

	brushShapeComboBox.Create("Brush Shape: ");
	brushShapeComboBox.SetTooltip("Choose shape for brush masking effect");
	brushShapeComboBox.AddItem(ICON_CIRCLE);
	brushShapeComboBox.AddItem(ICON_SQUARE);
	brushShapeComboBox.SetSelected(0);
	AddWidget(&brushShapeComboBox);

	saveTextureButton.Create("Save Texture");
	saveTextureButton.SetTooltip("Save edited texture.");
	saveTextureButton.OnClick([this] (wi::gui::EventArgs args) {

		Scene& scene = editor->GetCurrentScene();
		for (auto& selected : editor->translator.selected)
		{
			ObjectComponent* object = scene.objects.GetComponent(selected.entity);
			if (object == nullptr || object->meshID == INVALID_ENTITY)
				continue;

			MeshComponent* mesh = scene.meshes.GetComponent(object->meshID);
			if (mesh == nullptr || (mesh->vertex_uvset_0.empty() && mesh->vertex_uvset_1.empty()))
				continue;

			MaterialComponent* material = selected.subsetIndex >= 0 && selected.subsetIndex < (int)mesh->subsets.size() ? scene.materials.GetComponent(mesh->subsets[selected.subsetIndex].materialID) : nullptr;
			if (material == nullptr)
				continue;

			TextureSlot editTexture = GetEditTextureSlot(*material);

			uint64_t sel = textureSlotComboBox.GetItemUserData(textureSlotComboBox.GetSelected());

			wi::vector<uint8_t> texturefiledata;
			if (wi::helper::saveTextureToMemoryFile(editTexture.texture, "PNG", texturefiledata))
			{
				material->textures[sel].resource.SetFileData(texturefiledata);
				// Register into resource manager:
				material->textures[sel].resource = wi::resourcemanager::Load(
					material->textures[sel].name,
					wi::resourcemanager::Flags::NONE,
					texturefiledata.data(),
					texturefiledata.size()
				);
			}
			else
			{
				wi::helper::messageBox("Saving texture failed! :(");
			}
		}

	});
	AddWidget(&saveTextureButton);

	brushTextureButton.Create("");
	brushTextureButton.SetDescription("Brush tex: ");
	brushTextureButton.SetTooltip("Open an image to use as brush texture (splatting mode).\nSplat mode means that the texture will be relative to the brush position");
	brushTextureButton.sprites[wi::gui::IDLE].params.color = wi::Color::White();
	brushTextureButton.sprites[wi::gui::FOCUS].params.color = wi::Color::Gray();
	brushTextureButton.sprites[wi::gui::ACTIVE].params.color = wi::Color::White();
	brushTextureButton.sprites[wi::gui::DEACTIVATING].params.color = wi::Color::Gray();
	brushTextureButton.OnClick([this](wi::gui::EventArgs args) {
		if (brushTex.IsValid())
		{
			brushTex = {};
			brushTextureButton.SetImage({});
		}
		else
		{
			wi::helper::FileDialogParams params;
			params.type = wi::helper::FileDialogParams::OPEN;
			params.description = "Texture";
			params.extensions = wi::resourcemanager::GetSupportedImageExtensions();
			wi::helper::FileDialog(params, [this](std::string fileName) {
				wi::eventhandler::Subscribe_Once(wi::eventhandler::EVENT_THREAD_SAFE_POINT, [=](uint64_t userdata) {
					brushTex = wi::resourcemanager::Load(fileName);
					brushTextureButton.SetImage(brushTex);
					});
				});
		}
		});
	AddWidget(&brushTextureButton);

	revealTextureButton.Create("");
	revealTextureButton.SetDescription("Reveal tex: ");
	revealTextureButton.SetTooltip("Open an image to use as reveal mode texture.\nReveal mode means that the texture will use the UV of the mesh. It will be multiplied by brush tex.");
	revealTextureButton.sprites[wi::gui::IDLE].params.color = wi::Color::White();
	revealTextureButton.sprites[wi::gui::FOCUS].params.color = wi::Color::Gray();
	revealTextureButton.sprites[wi::gui::ACTIVE].params.color = wi::Color::White();
	revealTextureButton.sprites[wi::gui::DEACTIVATING].params.color = wi::Color::Gray();
	revealTextureButton.OnClick([this](wi::gui::EventArgs args) {
		if (revealTex.IsValid())
		{
			revealTex = {};
			revealTextureButton.SetImage({});
		}
		else
		{
			wi::helper::FileDialogParams params;
			params.type = wi::helper::FileDialogParams::OPEN;
			params.description = "Texture";
			params.extensions = wi::resourcemanager::GetSupportedImageExtensions();
			wi::helper::FileDialog(params, [this](std::string fileName) {
				wi::eventhandler::Subscribe_Once(wi::eventhandler::EVENT_THREAD_SAFE_POINT, [=](uint64_t userdata) {
					revealTex = wi::resourcemanager::Load(fileName);
					revealTextureButton.SetImage(revealTex);
					});
				});
		}
		});
	AddWidget(&revealTextureButton);

	SetVisible(false);
}

void PaintToolWindow::UpdateData(float dt)
{
	RecordHistory(INVALID_ENTITY);

	if (GetMode() == MODE_TEXTURE)
	{
		rotationSlider.SetVisible(true);
		textureSlotComboBox.SetVisible(true);
		brushShapeComboBox.SetVisible(true);
		saveTextureButton.SetVisible(true);
		brushTextureButton.SetVisible(true);
		revealTextureButton.SetVisible(true);
		alphaCheckBox.SetVisible(true);
	}
	else
	{
		rotationSlider.SetVisible(false);
		textureSlotComboBox.SetVisible(false);
		brushShapeComboBox.SetVisible(false);
		saveTextureButton.SetVisible(false);
		brushTextureButton.SetVisible(false);
		revealTextureButton.SetVisible(false);
		alphaCheckBox.SetVisible(false);
	}

	if (GetMode() == MODE_TERRAIN_MATERIAL)
	{
		colorPicker.SetVisible(false);
		for (auto& x : terrain_material_buttons)
		{
			x.SetVisible(true);
		}
	}
	else
	{
		colorPicker.SetVisible(true);
		for (auto& x : terrain_material_buttons)
		{
			x.SetVisible(false);
		}
	}

	if (GetMode() == MODE_SCULPTING_ADD || GetMode() == MODE_SCULPTING_SUBTRACT)
	{
		axisCombo.SetVisible(true);
		terrainCheckBox.SetVisible(true);
	}
	else
	{
		axisCombo.SetVisible(false);
		terrainCheckBox.SetVisible(false);
	}

	spaceComboBox.SetVisible(IsVertexPaintMode(GetMode()));

	rot -= dt;
	// by default, paint tool is on center of screen, this makes it easy to tweak radius with GUI:
	XMFLOAT2 posNew;
	posNew.x = (editor->renderPath != nullptr ? editor->renderPath->GetLogicalWidth() : editor->GetLogicalWidth()) * 0.5f;
	posNew.y = (editor->renderPath != nullptr ? editor->renderPath->GetLogicalHeight() : editor->GetLogicalHeight()) * 0.5f;
	if (editor->GetGUI().HasFocus() || wi::backlog::isActive())
	{
		pos = posNew;
		strokes.clear();
		return;
	}

	const bool pointer_down = wi::input::Down(wi::input::MOUSE_BUTTON_LEFT);
	if (!pointer_down)
	{
		stroke_dist = FLT_MAX;
		sculpting_normal = XMFLOAT3(0, 0, 0);
		if (!strokes.empty())
		{
			strokes.pop_front();
		}
	}

	posNew = XMFLOAT2(editor->currentMouse.x, editor->currentMouse.y);
	float pressureNew = pressureCheckBox.GetCheck() ? editor->currentMouse.w : 1.0f;

	const MODE mode = GetMode();
	const bool screen_space = IsScreenSpace();

	// Mouse wheel scroll adjusts brush radius:
	if (editor->currentMouse.z != 0)
	{
		const float min_radius = (mode == MODE_TEXTURE || screen_space) ? 1.0f : 0.01f;
		const float wheel_scale = (mode == MODE_TEXTURE || screen_space) ? 5.0f : 0.1f;
		radiusSlider.SetValue(std::max(min_radius, radiusSlider.GetValue() + editor->currentMouse.z * wheel_scale));
		if (mode == MODE_TEXTURE)
		{
			texture_paint_radius = radiusSlider.GetValue();
		}
		else if (mode == MODE_TERRAIN_MATERIAL)
		{
			terrain_paint_radius = radiusSlider.GetValue();
		}
		else if (screen_space)
		{
			screen_paint_radius = radiusSlider.GetValue();
		}
		else
		{
			vertex_paint_radius = radiusSlider.GetValue();
		}
	}

	const float radius = std::max(0.001f, radiusSlider.GetValue());
	const float amount = amountSlider.GetValue();
	const float smoothness = smoothnessSlider.GetValue();
	const wi::Color color = colorPicker.GetPickColor();
	const XMFLOAT4 color_float = color.toFloat4();
	const bool backfaces = backfaceCheckBox.GetCheck();
	const bool wireframe = wireCheckBox.GetCheck();
	const bool terrain_only = terrainCheckBox.GetCheck();
	const float spacing = spacingSlider.GetValue();
	const size_t stabilizer = (size_t)stabilizerSlider.GetValue();
	CommandList cmd;

	if (pointer_down)
	{
		Stroke stroke;
		stroke.position = posNew;
		stroke.pressure = pressureNew;
		strokes.push_back(stroke);
	}

	if (strokes.empty())
	{
		pos = posNew;
	}
	else
	{
		pos = strokes.front().position;
	}

	Scene& scene = editor->GetCurrentScene();
	const CameraComponent& camera = editor->GetCurrentEditorScene().camera;
	const XMMATRIX VP = camera.GetViewProjection();
	const XMVECTOR F = camera.GetAt();
	const float logicalWidth = editor->renderPath != nullptr ? editor->renderPath->GetLogicalWidth() : editor->GetLogicalWidth();
	const float logicalHeight = editor->renderPath != nullptr ? editor->renderPath->GetLogicalHeight() : editor->GetLogicalHeight();
	const float brush_rotation = wi::random::GetRandom(0.0f, rotationSlider.GetValue() * XM_2PI);

	// Build selection filters: if any object/hair is selected, painting only affects those selected entities.
	selected_objects.clear();
	selected_hairs.clear();
	if (!editor->translator.selected.empty())
	{
		for (size_t objectIndex = 0; objectIndex < scene.objects.GetCount(); ++objectIndex)
		{
			const Entity entity = scene.objects.GetEntity(objectIndex);
			const ObjectComponent& object = scene.objects[objectIndex];
			for (const auto& sel : editor->translator.selected)
			{
				if (sel.entity == entity || sel.entity == object.meshID || scene.Entity_IsDescendant(entity, sel.entity))
				{
					selected_objects.insert(entity);
					break;
				}
			}
		}
		for (size_t i = 0; i < scene.hairs.GetCount(); ++i)
		{
			const Entity hairEntity = scene.hairs.GetEntity(i);
			const wi::HairParticleSystem& hair = scene.hairs[i];
			for (const auto& sel : editor->translator.selected)
			{
				if (sel.entity == hairEntity || sel.entity == hair.meshID || scene.Entity_IsDescendant(hairEntity, sel.entity))
				{
					selected_hairs.insert(hairEntity);
					break;
				}
			}
		}
	}
	const bool filter_objects = !selected_objects.empty();
	const bool filter_hairs = !selected_hairs.empty();

	auto pick_target = [&](const Ray& pickRay, uint32_t filterMask, bool floor_fallback) -> wi::scene::PickResult
	{
		wi::scene::PickResult result;
		if (filter_objects)
		{
			pick_results.clear();
			scene.IntersectsAll(pick_results, pickRay, filterMask, ~0u);
			for (const auto& hit : pick_results)
			{
				if (selected_objects.count(hit.entity) > 0 && hit.distance < result.distance)
				{
					result = hit;
				}
			}
		}
		else
		{
			result = wi::scene::Pick(pickRay, filterMask, ~0u, scene);
		}

		if (result.entity == INVALID_ENTITY && floor_fallback)
		{
			// Fallback to floor plane at origin (0, 0, 0) with Y-up normal (0, 1, 0):
			const XMVECTOR rayOrigin = XMLoadFloat3(&pickRay.origin);
			const XMVECTOR rayDir = XMVector3Normalize(XMLoadFloat3(&pickRay.direction));
			const float oy = XMVectorGetY(rayOrigin);
			const float dy = XMVectorGetY(rayDir);
			if (std::abs(dy) > FLT_EPSILON)
			{
				const float t = -oy / dy;
				if (t > 0.0f)
				{
					const XMVECTOR hitPos = rayOrigin + rayDir * t;
					XMStoreFloat3(&result.position, hitPos);
					result.position.y = 0.0f;
					result.normal = XMFLOAT3(0, 1, 0);
					result.distance = t;
					XMStoreFloat4x4(&result.orientation, XMMatrixTranslation(result.position.x, result.position.y, result.position.z));
				}
			}
		}
		return result;
	};

	auto compute_vertex_dist = [&](const XMVECTOR& P, const XMVECTOR& worldCenter) -> float
	{
		if (screen_space)
		{
			const XMVECTOR clip = XMVector4Transform(XMVectorSetW(P, 1.0f), VP);
			const float w = XMVectorGetW(clip);
			if (w <= 0.0f)
				return FLT_MAX;
			const float ndc_z = XMVectorGetZ(clip) / w;
			if (ndc_z < 0.0f || ndc_z > 1.0f)
				return FLT_MAX;
			const float sx = (XMVectorGetX(clip) / w * 0.5f + 0.5f) * logicalWidth;
			const float sy = (-XMVectorGetY(clip) / w * 0.5f + 0.5f) * logicalHeight;
			return wi::math::Distance(XMFLOAT2(sx, sy), pos);
		}
		return wi::math::Distance(P, worldCenter);
	};

	const XMVECTOR spline_p0 = strokes.empty() ? XMVectorSet(posNew.x, posNew.y, pressureNew, 0) : XMVectorSet(strokes[0].position.x, strokes[0].position.y, strokes[0].pressure, 0);
	const XMVECTOR spline_p1 = strokes.size() < 2 ? spline_p0 : XMVectorSet(strokes[1].position.x, strokes[1].position.y, strokes[1].pressure, 0);
	const XMVECTOR spline_p2 = strokes.size() < 3 ? spline_p1 : XMVectorSet(strokes[2].position.x, strokes[2].position.y, strokes[2].pressure, 0);
	const XMVECTOR spline_p3 = strokes.size() < 4 ? spline_p2 : XMVectorSet(strokes[3].position.x, strokes[3].position.y, strokes[3].pressure, 0);

	int substep_count = 1;
	if (mode == MODE_TEXTURE || screen_space)
	{
		substep_count = (int)std::ceil(wi::math::Distance(pos, posNew) / std::max(1.0f, radius * pressureNew));
		substep_count = std::max(1, std::min(100, substep_count));
	}
	else
	{
		const float pixel_step = std::max(4.0f, spacing);
		substep_count = (int)std::ceil(wi::math::Distance(pos, posNew) / pixel_step);
		substep_count = std::max(1, std::min(20, substep_count));
	}

	for (int substep = 0; substep < substep_count; ++substep)
	{
		const float t = float(substep) / float(substep_count);

		float pressure = 1;
		const XMVECTOR spline_p = XMVectorCatmullRom(
			spline_p0,
			spline_p1,
			spline_p2,
			spline_p3,
			t
		);
		XMFLOAT2 pos_eval;
		XMStoreFloat2(&pos_eval, spline_p);
		stroke_dist += wi::math::Distance(pos, pos_eval);
		pos = pos_eval;
		pressure = XMVectorGetZ(spline_p);
		const float pressure_radius = std::max(0.001f, radius * pressure);
		bool pointer_moved = false;
		if (stroke_dist >= spacing)
		{
			pointer_moved = true;
			stroke_dist = 0;
		}
		const bool painting = pointer_moved && strokes.size() >= stabilizer;
		const Ray pickRay = (editor->renderPath != nullptr) ? wi::renderer::GetPickRay((long)pos.x, (long)pos.y, *editor->renderPath, camera) : editor->pickRay;

		switch (mode)
		{
		default:
			break;
		case MODE_TEXTURE:
		{
			brushIntersect = pick_target(pickRay, ~0u, false);

			ObjectComponent* object = scene.objects.GetComponent(brushIntersect.entity);
			if (object == nullptr || object->meshID == INVALID_ENTITY)
				break;

			MeshComponent* mesh = scene.meshes.GetComponent(object->meshID);
			if (mesh == nullptr || (mesh->vertex_uvset_0.empty() && mesh->vertex_uvset_1.empty()))
				break;

			Entity materialID = mesh->subsets[brushIntersect.subsetIndex].materialID;
			MaterialComponent* material = brushIntersect.subsetIndex >= 0 && brushIntersect.subsetIndex < (int)mesh->subsets.size() ? scene.materials.GetComponent(materialID) : nullptr;
			if (material == nullptr)
				break;

			int uvset = 0;
			TextureSlot editTexture = GetEditTextureSlot(*material, &uvset);

			if (has_flag(editTexture.texture.desc.misc_flags, ResourceMiscFlag::SPARSE))
				break;

			// Missing texture will be created a blank one:
			if (!editTexture.texture.IsValid())
			{
				std::string texturename = "painttool/";
				const NameComponent* materialname = scene.names.GetComponent(materialID);
				if (materialname != nullptr)
				{
					texturename += materialname->name;
					texturename += "_";
				}
				texturename += std::to_string(wi::random::GetRandom(std::numeric_limits<int>::max()));
				texturename += ".PNG";
				uint64_t sel = textureSlotComboBox.GetItemUserData(textureSlotComboBox.GetSelected());
				material->textures[sel].name = texturename;
				material->textures[sel].resource = wi::renderer::CreatePaintableTexture(1024, 1024, 1, wi::Color::White());
				editTexture = GetEditTextureSlot(*material, &uvset);

				wi::backlog::post("Paint Tool created default texture: " + texturename);
			}

			if (!editTexture.texture.IsValid())
				break;
			const TextureDesc& desc = editTexture.texture.GetDesc();
			auto& vertex_uvset = uvset == 0 ? mesh->vertex_uvset_0 : mesh->vertex_uvset_1;

			const float u = brushIntersect.bary.x;
			const float v = brushIntersect.bary.y;
			const float w = 1 - u - v;
			XMFLOAT2 uv;
			uv.x = vertex_uvset[brushIntersect.vertexID0].x * w +
				vertex_uvset[brushIntersect.vertexID1].x * u +
				vertex_uvset[brushIntersect.vertexID2].x * v;
			uv.y = vertex_uvset[brushIntersect.vertexID0].y * w +
				vertex_uvset[brushIntersect.vertexID1].y * u +
				vertex_uvset[brushIntersect.vertexID2].y * v;
			uv.x = uv.x * material->texMulAdd.x + material->texMulAdd.z;
			uv.y = uv.y * material->texMulAdd.y + material->texMulAdd.w;
			uint2 center = XMUINT2(uint32_t(int(uv.x * desc.width) % desc.width), uint32_t(int(uv.y * desc.height) % desc.height));

			if (painting)
			{
				GraphicsDevice* device = wi::graphics::GetDevice();
				if (!cmd.IsValid())
				{
					cmd = device->BeginCommandList();
				}

				RecordHistory(materialID, cmd);

				// Need to requery this because RecordHistory might swap textures on material:
				editTexture = GetEditTextureSlot(*material, &uvset);

				wi::renderer::PaintTextureParams paintparams = {};

				paintparams.editTex = editTexture.texture;
				if (brushTex.IsValid())
				{
					paintparams.brushTex = brushTex.GetTexture();
				}
				if (revealTex.IsValid())
				{
					paintparams.revealTex = revealTex.GetTexture();
				}

				paintparams.push.xPaintBrushCenter = center;
				paintparams.push.xPaintBrushRadius = (uint32_t)pressure_radius;
				if (brushShapeComboBox.GetSelected() == 1)
				{
					paintparams.push.xPaintBrushRadius = (uint)std::ceil((float(paintparams.push.xPaintBrushRadius) * 2 / std::sqrt(2.0f))); // square shape, diagonal dispatch size
				}
				paintparams.push.xPaintBrushAmount = amount;
				paintparams.push.xPaintBrushSmoothness = smoothness;
				paintparams.push.xPaintBrushColor = color.rgba;
				paintparams.push.xPaintRedirectAlpha = alphaCheckBox.GetCheck();
				paintparams.push.xPaintBrushRotation = brush_rotation;
				paintparams.push.xPaintBrushShape = (uint)brushShapeComboBox.GetSelected();

				wi::renderer::PaintIntoTexture(paintparams);
			}
			if (substep == substep_count - 1)
			{
				wi::renderer::PaintRadius paintrad;
				paintrad.objectEntity = brushIntersect.entity;
				paintrad.subset = brushIntersect.subsetIndex;
				paintrad.radius = radius;
				paintrad.center = center;
				paintrad.uvset = uvset;
				paintrad.dimensions.x = desc.width;
				paintrad.dimensions.y = desc.height;
				paintrad.rotation = brush_rotation;
				paintrad.shape = (uint)brushShapeComboBox.GetSelected();
				wi::renderer::DrawPaintRadius(paintrad);
			}
		}
		break;

		case MODE_TERRAIN_MATERIAL:
		{
			brushIntersect = pick_target(pickRay, wi::enums::FILTER_TERRAIN, true);
			if (brushIntersect.distance == FLT_MAX)
				break;

			const Sphere sphere = Sphere(brushIntersect.position, radius);
			const XMVECTOR CENTER = XMLoadFloat3(&sphere.center);

			wi::terrain::Terrain* terrain = nullptr;
			for (size_t i = 0; i < scene.terrains.GetCount(); ++i)
			{
				for (auto& chunk : scene.terrains[i].chunks)
				{
					if (brushIntersect.entity == chunk.second.entity)
					{
						terrain = &scene.terrains[i];
						break;
					}
				}
			}
			if (terrain == nullptr && scene.terrains.GetCount() > 0)
			{
				terrain = &scene.terrains[0];
			}
			if (terrain == nullptr)
				break;

			for (auto& chunk : terrain->chunks)
			{
				auto& chunk_data = chunk.second;
				if (filter_objects && selected_objects.count(chunk_data.entity) == 0)
					continue;

				const ObjectComponent* object = scene.objects.GetComponent(chunk_data.entity);
				if (object == nullptr || object->meshID == INVALID_ENTITY)
					continue;

				const size_t objectIndex = scene.objects.GetIndex(chunk_data.entity);
				const wi::primitive::AABB& aabb = scene.aabb_objects[objectIndex];
				if (!sphere.intersects(aabb))
					continue;

				const MeshComponent* mesh = scene.meshes.GetComponent(chunk_data.entity);
				if (mesh == nullptr || (mesh->vertex_uvset_0.empty() && mesh->vertex_uvset_1.empty()))
					continue;

				const XMMATRIX W = XMLoadFloat4x4(&scene.matrix_objects[objectIndex]);

				if (painting)
				{
					chunk_data.enable_blendmap_layer(terrain_material_layer);
					uint8_t* pixels = chunk_data.blendmap_layers[terrain_material_layer].pixels.data();

					bool rebuild = false;
					for (size_t j = 0; j < mesh->vertex_positions.size(); ++j)
					{
						XMVECTOR P = XMLoadFloat3(&mesh->vertex_positions[j]);
						P = XMVector3Transform(P, W);

						if (!sphere.intersects(P))
							continue;

						XMVECTOR N = XMLoadFloat3(&mesh->vertex_normals[j]);
						N = XMVector3Normalize(XMVector3TransformNormal(N, W));

						if (!backfaces && XMVectorGetX(XMVector3Dot(F, N)) > 0)
							continue;

						const float dist = wi::math::Distance(P, CENTER);
						if (dist <= pressure_radius)
						{
							RecordHistory(chunk_data.entity);
							rebuild = true;
							const float affection = amount * wi::math::SmoothStep(0, smoothness, 1 - dist / pressure_radius);

							float vcol = float(pixels[j]) / 255.0f;
							vcol = wi::math::Lerp(vcol, 1, affection);
							pixels[j] = uint8_t(vcol * 255);

							// blend out layers above:
							for (size_t l = terrain_material_layer + 1; l < chunk_data.blendmap_layers.size(); ++l)
							{
								vcol = float(chunk_data.blendmap_layers[l].pixels[j]) / 255.0f;
								vcol = wi::math::Lerp(vcol, 0, affection);
								chunk_data.blendmap_layers[l].pixels[j] = uint8_t(vcol * 255);
							}
						}
					}
					if (rebuild)
					{
						chunk_data.blendmap = {};
						terrain->CreateChunkRegionTexture(chunk_data);
						if (chunk_data.vt != nullptr)
						{
							chunk_data.vt->invalidate();
						}
					}
				}
			}
		}
		break;

		case MODE_VERTEXCOLOR:
		case MODE_WIND:
		{
			brushIntersect = pick_target(pickRay, wi::enums::FILTER_OBJECT_ALL, true);
			if (!screen_space && brushIntersect.distance == FLT_MAX)
				break;

			const Sphere sphere = Sphere(brushIntersect.position, radius);
			const XMVECTOR CENTER = XMLoadFloat3(&sphere.center);

			for (size_t objectIndex = 0; objectIndex < scene.objects.GetCount(); ++objectIndex)
			{
				Entity entity = scene.objects.GetEntity(objectIndex);
				if (filter_objects && selected_objects.count(entity) == 0)
					continue;

				if (screen_space)
				{
					if (!camera.frustum.CheckBoxFast(scene.aabb_objects[objectIndex]))
						continue;
				}
				else
				{
					if (!sphere.intersects(scene.aabb_objects[objectIndex]))
						continue;
				}

				ObjectComponent& object = scene.objects[objectIndex];
				if (object.meshID == INVALID_ENTITY)
					continue;

				MeshComponent* mesh = scene.meshes.GetComponent(object.meshID);
				if (mesh == nullptr)
					continue;

				for (auto& x : mesh->subsets)
				{
					MaterialComponent* material = scene.materials.GetComponent(x.materialID);
					if (material != nullptr)
					{
						switch (mode)
						{
						case MODE_VERTEXCOLOR:
							material->SetUseVertexColors(true);
							break;
						case MODE_WIND:
							material->SetUseWind(true);
							break;
						default:
							break;
						}
					}
				}

				const ArmatureComponent* armature = mesh->IsSkinned() ? scene.armatures.GetComponent(mesh->armatureID) : nullptr;

				const TransformComponent* transform = scene.transforms.GetComponent(entity);
				if (transform == nullptr)
					continue;

				const XMMATRIX W = XMLoadFloat4x4(&transform->world);

				bool rebuild = false;

				if (painting)
				{
					switch (mode)
					{
					case MODE_VERTEXCOLOR:
						if (mesh->vertex_colors.empty())
						{
							mesh->vertex_colors.resize(mesh->vertex_positions.size(), wi::Color::White().rgba); // fill white
							rebuild = true;
						}
						break;
					case MODE_WIND:
						if (mesh->vertex_windweights.empty())
						{
							mesh->vertex_windweights.resize(mesh->vertex_positions.size(), 0xFF); // fill max affection
							rebuild = true;
						}
						break;
					default:
						break;
					}

					for (size_t j = 0; j < mesh->vertex_positions.size(); ++j)
					{
						XMVECTOR P, N;
						if (armature == nullptr)
						{
							P = XMLoadFloat3(&mesh->vertex_positions[j]);
							N = j < mesh->vertex_normals.size() ? XMLoadFloat3(&mesh->vertex_normals[j]) : XMVectorSet(0, 1, 0, 0);
						}
						else
						{
							P = wi::scene::SkinVertex(*mesh, *armature, (uint32_t)j, &N);
						}
						P = XMVector3Transform(P, W);
						N = XMVector3Normalize(XMVector3TransformNormal(N, W));

						if (!backfaces && XMVectorGetX(XMVector3Dot(F, N)) > 0)
							continue;

						const float dist = compute_vertex_dist(P, CENTER);
						if (dist <= pressure_radius)
						{
							RecordHistory(object.meshID);
							rebuild = true;
							const float affection = amount * wi::math::SmoothStep(0, smoothness, 1 - dist / pressure_radius);

							switch (mode)
							{
							case MODE_VERTEXCOLOR:
							{
								wi::Color vcol = mesh->vertex_colors[j];
								vcol = wi::Color::lerp(vcol, color, affection);
								mesh->vertex_colors[j] = vcol.rgba;
							}
							break;
							case MODE_WIND:
							{
								wi::Color vcol = wi::Color(0, 0, 0, mesh->vertex_windweights[j]);
								vcol = wi::Color::lerp(vcol, color, affection);
								mesh->vertex_windweights[j] = vcol.getA();
							}
							break;
							default:
								break;
							}
						}
					}
				}

				if (wireframe && substep == substep_count - 1)
				{
					uint32_t first_subset = 0;
					uint32_t last_subset = 0;
					mesh->GetLODSubsetRange(0, first_subset, last_subset);
					for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
					{
						const MeshComponent::MeshSubset& subset = mesh->subsets[subsetIndex];
						for (size_t j = 0; j < subset.indexCount; j += 3)
						{
							const uint32_t triangle[] = {
								mesh->indices[subset.indexOffset + j + 0],
								mesh->indices[subset.indexOffset + j + 1],
								mesh->indices[subset.indexOffset + j + 2],
							};

							const XMVECTOR P[arraysize(triangle)] = {
								XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[0]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[0]), W),
								XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[1]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[1]), W),
								XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[2]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[2]), W),
							};

							wi::renderer::RenderableTriangle tri;
							XMStoreFloat3(&tri.positionA, P[0]);
							XMStoreFloat3(&tri.positionB, P[1]);
							XMStoreFloat3(&tri.positionC, P[2]);
							if (mode == MODE_WIND && !mesh->vertex_windweights.empty())
							{
								tri.colorA = wi::Color::lerp(wi::Color::Black(), wi::Color::White(), float(mesh->vertex_windweights[triangle[0]]) / 255.0f);
								tri.colorB = wi::Color::lerp(wi::Color::Black(), wi::Color::White(), float(mesh->vertex_windweights[triangle[1]]) / 255.0f);
								tri.colorC = wi::Color::lerp(wi::Color::Black(), wi::Color::White(), float(mesh->vertex_windweights[triangle[2]]) / 255.0f);
							}
							else if (mode == MODE_VERTEXCOLOR && !mesh->vertex_colors.empty())
							{
								tri.colorA = wi::Color(mesh->vertex_colors[triangle[0]]);
								tri.colorB = wi::Color(mesh->vertex_colors[triangle[1]]);
								tri.colorC = wi::Color(mesh->vertex_colors[triangle[2]]);
							}
							else
							{
								tri.colorA = wi::Color::White();
								tri.colorB = wi::Color::White();
								tri.colorC = wi::Color::White();
							}
							wi::renderer::DrawTriangle(tri, true);
						}
					}
				}

				if (rebuild)
				{
					mesh->CreateRenderData();
				}
			}
		}
		break;

		case MODE_SCULPTING_ADD:
		case MODE_SCULPTING_SUBTRACT:
		{
			brushIntersect = pick_target(pickRay, terrain_only ? wi::enums::FILTER_TERRAIN : wi::enums::FILTER_OBJECT_ALL, true);
			if (!screen_space && brushIntersect.distance == FLT_MAX)
				break;

			const Sphere sphere = Sphere(brushIntersect.position, radius);
			const XMVECTOR CENTER = XMLoadFloat3(&sphere.center);

			for (size_t objectIndex = 0; objectIndex < scene.objects.GetCount(); ++objectIndex)
			{
				Entity entity = scene.objects.GetEntity(objectIndex);
				if (filter_objects && selected_objects.count(entity) == 0)
					continue;

				if (screen_space)
				{
					if (!camera.frustum.CheckBoxFast(scene.aabb_objects[objectIndex]))
						continue;
				}
				else
				{
					if (!sphere.intersects(scene.aabb_objects[objectIndex]))
						continue;
				}

				ObjectComponent& object = scene.objects[objectIndex];
				if (object.meshID == INVALID_ENTITY)
					continue;
				if (terrain_only && (object.GetFilterMask() & wi::enums::FILTER_TERRAIN) == 0)
					continue;

				MeshComponent* mesh = scene.meshes.GetComponent(object.meshID);
				if (mesh == nullptr)
					continue;

				const ArmatureComponent* armature = mesh->IsSkinned() ? scene.armatures.GetComponent(mesh->armatureID) : nullptr;

				const TransformComponent* transform = scene.transforms.GetComponent(entity);
				if (transform == nullptr)
					continue;

				const XMMATRIX W = XMLoadFloat4x4(&transform->world);
				const XMMATRIX W_inv = XMMatrixInverse(nullptr, W);
				const AxisLock axis_lock = (AxisLock)axisCombo.GetItemUserData(axisCombo.GetSelected());

				bool rebuild = false;
				XMVECTOR avgNormal = XMVectorZero();
				if (painting)
				{
					sculpting_indices.clear();
					sculpting_indices.reserve(mesh->vertex_positions.size());

					for (size_t j = 0; j < mesh->vertex_positions.size(); ++j)
					{
						XMVECTOR P, N;
						if (armature == nullptr)
						{
							P = XMLoadFloat3(&mesh->vertex_positions[j]);
							N = j < mesh->vertex_normals.size() ? XMLoadFloat3(&mesh->vertex_normals[j]) : XMVectorSet(0, 1, 0, 0);
						}
						else
						{
							P = wi::scene::SkinVertex(*mesh, *armature, (uint32_t)j, &N);
						}
						P = XMVector3Transform(P, W);
						N = XMVector3Normalize(XMVector3TransformNormal(N, W));

						const float dotN = XMVectorGetX(XMVector3Dot(F, N));
						if (!backfaces && dotN > 0)
							continue;

						const float dist = compute_vertex_dist(P, CENTER);
						if (dist <= pressure_radius)
						{
							const float affection = amount * wi::math::SmoothStep(0, smoothness, 1 - dist / pressure_radius);
							sculpting_indices.push_back({ j, affection });
							avgNormal = XMVectorAdd(avgNormal, N);
						}
					}

					wi::terrain::Terrain* terrain = nullptr;
					wi::terrain::ChunkData* chunk_data = nullptr;
					if (object.GetFilterMask() & wi::enums::FILTER_TERRAIN)
					{
						for (size_t i = 0; i < scene.terrains.GetCount(); ++i)
						{
							for (auto& it : scene.terrains[i].chunks)
							{
								if (it.second.entity == entity)
								{
									terrain = &scene.terrains[i];
									chunk_data = &it.second;
									break;
								}
							}
						}
					}

					if (!sculpting_indices.empty())
					{
						XMVECTOR sculptDir;
						switch (axis_lock)
						{
						default:
						case PaintToolWindow::AxisLock::Disabled:
							if (XMVectorGetX(XMVector3LengthSq(XMLoadFloat3(&sculpting_normal))) < FLT_EPSILON)
							{
								if (brushIntersect.entity != INVALID_ENTITY)
								{
									sculpting_normal = brushIntersect.normal;
								}
								else if (XMVectorGetX(XMVector3LengthSq(avgNormal)) >= FLT_EPSILON)
								{
									XMStoreFloat3(&sculpting_normal, XMVector3Normalize(avgNormal));
								}
								else
								{
									sculpting_normal = brushIntersect.normal;
								}
							}
							sculptDir = XMVector3TransformNormal(XMVector3Normalize(XMLoadFloat3(&sculpting_normal)), W_inv);
							break;
						case PaintToolWindow::AxisLock::X:
							sculpting_normal = XMFLOAT3(1, 0, 0);
							sculptDir = XMLoadFloat3(&sculpting_normal);
							break;
						case PaintToolWindow::AxisLock::Y:
							sculpting_normal = XMFLOAT3(0, 1, 0);
							sculptDir = XMLoadFloat3(&sculpting_normal);
							break;
						case PaintToolWindow::AxisLock::Z:
							sculpting_normal = XMFLOAT3(0, 0, 1);
							sculptDir = XMLoadFloat3(&sculpting_normal);
							break;
						}

						RecordHistory(object.meshID);
						rebuild = true;

						for (auto& x : sculpting_indices)
						{
							XMVECTOR PL = XMLoadFloat3(&mesh->vertex_positions[x.ind]);
							switch (mode)
							{
							case MODE_SCULPTING_ADD:
								PL += sculptDir * x.affection;
								break;
							case MODE_SCULPTING_SUBTRACT:
								PL -= sculptDir * x.affection;
								break;
							default:
								break;
							}
							XMStoreFloat3(&mesh->vertex_positions[x.ind], PL);

							if (chunk_data != nullptr)
							{
								float height = mesh->vertex_positions[x.ind].y;
								chunk_data->heightmap_data[x.ind] = uint16_t(wi::math::InverseLerp(terrain->bottomLevel, terrain->topLevel, height) * 65535);
							}
						}

						if (mesh->bvh.IsValid())
						{
							mesh->BuildBVH();
						}

						if (chunk_data != nullptr)
						{
							chunk_data->heightmap = {};
							terrain->CreateChunkRegionTexture(*chunk_data);
						}
					}
				}

				if (wireframe && substep == substep_count - 1)
				{
					uint32_t first_subset = 0;
					uint32_t last_subset = 0;
					mesh->GetLODSubsetRange(0, first_subset, last_subset);
					for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
					{
						const MeshComponent::MeshSubset& subset = mesh->subsets[subsetIndex];
						for (size_t j = 0; j < subset.indexCount; j += 3)
						{
							const uint32_t triangle[] = {
								mesh->indices[subset.indexOffset + j + 0],
								mesh->indices[subset.indexOffset + j + 1],
								mesh->indices[subset.indexOffset + j + 2],
							};
							const XMVECTOR P[arraysize(triangle)] = {
								XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[0]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[0]), W),
								XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[1]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[1]), W),
								XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[2]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[2]), W),
							};

							wi::renderer::RenderableTriangle tri;
							XMStoreFloat3(&tri.positionA, P[0]);
							XMStoreFloat3(&tri.positionB, P[1]);
							XMStoreFloat3(&tri.positionC, P[2]);
							tri.colorA.w = 0.8f;
							tri.colorB.w = 0.8f;
							tri.colorC.w = 0.8f;
							wi::renderer::DrawTriangle(tri, true);
						}
					}

					if (brushIntersect.distance < FLT_MAX)
					{
						XMVECTOR dirVis = XMVectorGetX(XMVector3LengthSq(XMLoadFloat3(&sculpting_normal))) >= FLT_EPSILON
							? XMLoadFloat3(&sculpting_normal)
							: XMLoadFloat3(&brushIntersect.normal);
						wi::renderer::RenderableLine sculpt_dir_line;
						sculpt_dir_line.color_start = XMFLOAT4(0, 1, 0, 1);
						sculpt_dir_line.color_end = XMFLOAT4(0, 1, 0, 1);
						sculpt_dir_line.start = brushIntersect.position;
						XMStoreFloat3(
							&sculpt_dir_line.end,
							XMLoadFloat3(&sculpt_dir_line.start) +
							XMVector3Normalize(dirVis)
						);
						wi::renderer::DrawLine(sculpt_dir_line);
					}
				}

				if (rebuild)
				{
					mesh->ComputeNormals(MeshComponent::COMPUTE_NORMALS_SMOOTH_FAST);
				}
			}
		}
		break;

		case MODE_SOFTBODY_PINNING:
		case MODE_SOFTBODY_PHYSICS:
		{
			brushIntersect = pick_target(pickRay, wi::enums::FILTER_OBJECT_ALL, true);
			if (!screen_space && brushIntersect.distance == FLT_MAX)
				break;

			const Sphere sphere = Sphere(brushIntersect.position, radius);
			const XMVECTOR CENTER = XMLoadFloat3(&sphere.center);

			for (size_t objectIndex = 0; objectIndex < scene.objects.GetCount(); ++objectIndex)
			{
				Entity entity = scene.objects.GetEntity(objectIndex);
				if (filter_objects && selected_objects.count(entity) == 0)
					continue;

				if (screen_space)
				{
					if (!camera.frustum.CheckBoxFast(scene.aabb_objects[objectIndex]))
						continue;
				}
				else
				{
					if (!sphere.intersects(scene.aabb_objects[objectIndex]))
						continue;
				}

				ObjectComponent& object = scene.objects[objectIndex];
				if (object.meshID == INVALID_ENTITY)
					continue;

				const MeshComponent* mesh = scene.meshes.GetComponent(object.meshID);
				if (mesh == nullptr)
					continue;

				SoftBodyPhysicsComponent* softbody = scene.softbodies.GetComponent(object.meshID);
				if (softbody == nullptr || softbody->physicsobject == nullptr)
					continue;

				// Painting:
				if (painting)
				{
					for (size_t j = 0; j < mesh->vertex_positions.size(); ++j)
					{
						XMVECTOR P = SkinVertex(*mesh, *softbody, (uint32_t)j);

						const float dist = compute_vertex_dist(P, CENTER);
						if (dist <= pressure_radius)
						{
							RecordHistory(object.meshID);
							softbody->weights[j] = (mode == MODE_SOFTBODY_PINNING ? 0.0f : 1.0f);
							softbody->Reset();
						}
					}
				}

				// Visualizing:
				if (substep == substep_count - 1)
				{
					uint32_t first_subset = 0;
					uint32_t last_subset = 0;
					mesh->GetLODSubsetRange(0, first_subset, last_subset);
					for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
					{
						const MeshComponent::MeshSubset& subset = mesh->subsets[subsetIndex];
						for (size_t j = 0; j < subset.indexCount; j += 3)
						{
							const uint32_t i0 = mesh->indices[subset.indexOffset + j + 0];
							const uint32_t i1 = mesh->indices[subset.indexOffset + j + 1];
							const uint32_t i2 = mesh->indices[subset.indexOffset + j + 2];
							const float weight0 = softbody->weights[i0];
							const float weight1 = softbody->weights[i1];
							const float weight2 = softbody->weights[i2];
							XMVECTOR N0 = XMVectorZero(), N1 = XMVectorZero(), N2 = XMVectorZero();
							wi::renderer::RenderableTriangle tri;
							XMVECTOR P0 = SkinVertex(*mesh, *softbody, i0, &N0);
							XMVECTOR P1 = SkinVertex(*mesh, *softbody, i1, &N1);
							XMVECTOR P2 = SkinVertex(*mesh, *softbody, i2, &N2);
							XMStoreFloat3(&tri.positionA, P0 + N0 * 0.01f);
							XMStoreFloat3(&tri.positionB, P1 + N1 * 0.01f);
							XMStoreFloat3(&tri.positionC, P2 + N2 * 0.01f);
							if (weight0 == 0)
								tri.colorA = XMFLOAT4(1, 1, 0, 1);
							else
								tri.colorA = XMFLOAT4(1, 1, 1, 1);
							if (weight1 == 0)
								tri.colorB = XMFLOAT4(1, 1, 0, 1);
							else
								tri.colorB = XMFLOAT4(1, 1, 1, 1);
							if (weight2 == 0)
								tri.colorC = XMFLOAT4(1, 1, 0, 1);
							else
								tri.colorC = XMFLOAT4(1, 1, 1, 1);
							if (wireframe)
							{
								wi::renderer::DrawTriangle(tri, true);
							}
							if (weight0 == 0 && weight1 == 0 && weight2 == 0)
							{
								tri.colorA = tri.colorB = tri.colorC = XMFLOAT4(1, 0, 0, 0.8f);
								wi::renderer::DrawTriangle(tri);
							}
						}
					}
				}
			}
		}
		break;

		case MODE_HAIRPARTICLE_ADD_TRIANGLE:
		case MODE_HAIRPARTICLE_REMOVE_TRIANGLE:
		case MODE_HAIRPARTICLE_LENGTH:
		{
			brushIntersect = pick_target(pickRay, wi::enums::FILTER_OBJECT_ALL, true);
			if (!screen_space && brushIntersect.distance == FLT_MAX)
				break;

			const Sphere sphere = Sphere(brushIntersect.position, radius);
			const XMVECTOR CENTER = XMLoadFloat3(&sphere.center);

			for (size_t i = 0; i < scene.hairs.GetCount(); ++i)
			{
				wi::HairParticleSystem& hair = scene.hairs[i];
				const Entity hairEntity = scene.hairs.GetEntity(i);
				if (filter_hairs && selected_hairs.count(hairEntity) == 0)
					continue;
				if (hair.meshID == INVALID_ENTITY)
					continue;
				if (screen_space)
				{
					if (!camera.frustum.CheckBoxFast(hair.aabb))
						continue;
				}
				else
				{
					if (!sphere.intersects(hair.aabb))
						continue;
				}

				MeshComponent* mesh = scene.meshes.GetComponent(hair.meshID);
				if (mesh == nullptr)
					continue;

				const ArmatureComponent* armature = mesh->IsSkinned() ? scene.armatures.GetComponent(mesh->armatureID) : nullptr;

				const TransformComponent* transform = scene.transforms.GetComponent(hairEntity);
				if (transform == nullptr)
					continue;

				const XMMATRIX W = XMLoadFloat4x4(&transform->world);

				if (painting)
				{
					for (size_t j = 0; j < mesh->vertex_positions.size(); ++j)
					{
						XMVECTOR P, N;
						if (armature == nullptr)
						{
							P = XMLoadFloat3(&mesh->vertex_positions[j]);
							N = j < mesh->vertex_normals.size() ? XMLoadFloat3(&mesh->vertex_normals[j]) : XMVectorSet(0, 1, 0, 0);
						}
						else
						{
							P = wi::scene::SkinVertex(*mesh, *armature, (uint32_t)j, &N);
						}
						P = XMVector3Transform(P, W);
						N = XMVector3Normalize(XMVector3TransformNormal(N, W));

						if (!backfaces && XMVectorGetX(XMVector3Dot(F, N)) > 0)
							continue;

						const float dist = compute_vertex_dist(P, CENTER);
						if (dist <= pressure_radius)
						{
							RecordHistory(hairEntity);
							switch (mode)
							{
							case MODE_HAIRPARTICLE_ADD_TRIANGLE:
								hair.vertex_lengths[j] = 1.0f;
								break;
							case MODE_HAIRPARTICLE_REMOVE_TRIANGLE:
								hair.vertex_lengths[j] = 0;
								break;
							case MODE_HAIRPARTICLE_LENGTH:
								if (hair.vertex_lengths[j] > 0) // don't change distribution
								{
									const float affection = amount * wi::math::SmoothStep(0, smoothness, 1 - dist / pressure_radius);
									hair.vertex_lengths[j] = wi::math::Lerp(hair.vertex_lengths[j], color_float.w, affection);
									// don't let it "remove" the vertex by keeping its length above zero:
									//	(because if removed, distribution also changes which might be distracting)
									hair.vertex_lengths[j] = wi::math::Clamp(hair.vertex_lengths[j], 1.0f / 255.0f, 1.0f);
								}
								break;
							default:
								break;
							}
							hair._flags |= wi::HairParticleSystem::REBUILD_BUFFERS;
						}
					}
				}

				if (hair._flags & wi::HairParticleSystem::REBUILD_BUFFERS)
				{
					for (size_t ti = 0; ti < scene.terrains.GetCount(); ++ti)
					{
						for (auto& it : scene.terrains[ti].chunks)
						{
							if (scene.Entity_IsDescendant(hairEntity, it.second.entity))
							{
								// Save modified grass lengths onto the painted patch's region mask:
								uint32_t region = wi::terrain::MATERIAL_BASE;
								for (const wi::terrain::ChunkData::GrassPatch& patch : it.second.grass_patches)
								{
									if (patch.entity == hairEntity)
									{
										region = patch.region;
										break;
									}
								}
								if (region < wi::terrain::MATERIAL_COUNT)
								{
									it.second.grass_region_lengths[region] = hair.vertex_lengths;
								}
								break;
							}
						}
					}
				}

				if (wireframe && substep == substep_count - 1)
				{
					uint32_t first_subset = 0;
					uint32_t last_subset = 0;
					mesh->GetLODSubsetRange(0, first_subset, last_subset);
					for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
					{
						const MeshComponent::MeshSubset& subset = mesh->subsets[subsetIndex];
						for (size_t j = 0; j < subset.indexCount; j += 3)
						{
							const uint32_t triangle[] = {
								mesh->indices[subset.indexOffset + j + 0],
								mesh->indices[subset.indexOffset + j + 1],
								mesh->indices[subset.indexOffset + j + 2],
							};
							const XMVECTOR P[arraysize(triangle)] = {
								XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[0]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[0]), W),
								XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[1]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[1]), W),
								XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[2]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[2]), W),
							};

							wi::renderer::RenderableTriangle tri;
							XMStoreFloat3(&tri.positionA, P[0]);
							XMStoreFloat3(&tri.positionB, P[1]);
							XMStoreFloat3(&tri.positionC, P[2]);
							wi::renderer::DrawTriangle(tri, true);
						}
					}

					for (size_t j = 0; j < hair.indices.size() && wireframe; j += 3)
					{
						const uint32_t triangle[] = {
							hair.indices[j + 0],
							hair.indices[j + 1],
							hair.indices[j + 2],
						};
						const XMVECTOR P[arraysize(triangle)] = {
							XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[0]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[0]), W),
							XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[1]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[1]), W),
							XMVector3Transform(armature == nullptr ? XMLoadFloat3(&mesh->vertex_positions[triangle[2]]) : wi::scene::SkinVertex(*mesh, *armature, triangle[2]), W),
						};

						wi::renderer::RenderableTriangle tri;
						XMStoreFloat3(&tri.positionA, P[0]);
						XMStoreFloat3(&tri.positionB, P[1]);
						XMStoreFloat3(&tri.positionC, P[2]);
						tri.colorA = tri.colorB = tri.colorC = XMFLOAT4(1, 0, 1, 0.9f);
						wi::renderer::DrawTriangle(tri, false);
					}
				}
			}
		}
		break;

		}
	}

	while (strokes.size() > stabilizer)
	{
		strokes.pop_front();
	}
}


namespace PaintTool_Internal
{
	PipelineState pso;

	void LoadShaders()
	{
		GraphicsDevice* device = wi::graphics::GetDevice();

		{
			PipelineStateDesc desc;

			desc.vs = wi::renderer::GetShader(wi::enums::VSTYPE_VERTEXCOLOR);
			desc.ps = wi::renderer::GetShader(wi::enums::PSTYPE_VERTEXCOLOR);
			desc.il = wi::renderer::GetInputLayout(wi::enums::ILTYPE_VERTEXCOLOR);
			desc.dss = wi::renderer::GetDepthStencilState(wi::enums::DSSTYPE_DEPTHDISABLED);
			desc.rs = wi::renderer::GetRasterizerState(wi::enums::RSTYPE_DOUBLESIDED);
			desc.bs = wi::renderer::GetBlendState(wi::enums::BSTYPE_TRANSPARENT);
			desc.pt = PrimitiveTopology::TRIANGLELIST;

			device->CreatePipelineState(&desc, &pso);
		}
	}

	struct Vertex
	{
		XMFLOAT4 position;
		XMFLOAT4 color;
	};
}
using namespace PaintTool_Internal;

void PaintToolWindow::DrawBrush(const wi::Canvas& canvas, CommandList cmd) const
{
	const MODE mode = GetMode();
	if (mode == MODE_DISABLED || mode == MODE_TEXTURE || wi::backlog::isActive())
		return;

	const bool screen_space = IsScreenSpace();
	if (!screen_space && brushIntersect.distance == FLT_MAX)
		return;

	static bool shaders_loaded = false;
	if (!shaders_loaded)
	{
		shaders_loaded = true;
		static wi::eventhandler::Handle handle = wi::eventhandler::Subscribe(wi::eventhandler::EVENT_RELOAD_SHADERS, [](uint64_t userdata) { LoadShaders(); });
		LoadShaders();
	}

	const CameraComponent& camera = editor->GetCurrentEditorScene().camera;

	GraphicsDevice* device = wi::graphics::GetDevice();

	device->EventBegin("Paint Tool", cmd);
	device->BindPipelineState(&pso, cmd);

	const float brushRadius = radiusSlider.GetValue();
	const XMMATRIX W = screen_space
		? (XMMatrixRotationZ(rot) * XMMatrixScaling(brushRadius, brushRadius, 1.0f) * XMMatrixTranslation(pos.x, pos.y, 0.0f))
		: (XMMatrixRotationY(rot) * XMMatrixScaling(brushRadius, brushRadius, brushRadius) * XMLoadFloat4x4(&brushIntersect.orientation));

	const uint32_t segmentCount = 36;
	const uint32_t circle_triangleCount = segmentCount * 2;
	uint32_t vertexCount = circle_triangleCount * 3;
	GraphicsDevice::GPUAllocation mem = device->AllocateGPU(sizeof(Vertex) * vertexCount, cmd);
	uint8_t* dst = (uint8_t*)mem.data;
	for (uint32_t i = 0; i < segmentCount; ++i)
	{
		const float angle0 = (float)i / (float)segmentCount * XM_2PI;
		const float angle1 = (float)(i + 1) / (float)segmentCount * XM_2PI;

		// circle:
		const float radius = 1;
		const float radius_outer = radius + 0.1f;
		float brightness = i % 2 == 0 ? 1.0f : 0.0f;
		XMFLOAT4 color_inner = XMFLOAT4(brightness, brightness, brightness, 1);
		XMFLOAT4 color_outer = XMFLOAT4(brightness, brightness, brightness, 0);
		Vertex verts[6];
		if (screen_space)
		{
			verts[0] = { XMFLOAT4(std::sin(angle0) * radius, std::cos(angle0) * radius, 0, 1), color_inner };
			verts[1] = { XMFLOAT4(std::sin(angle1) * radius, std::cos(angle1) * radius, 0, 1), color_inner };
			verts[2] = { XMFLOAT4(std::sin(angle0) * radius_outer, std::cos(angle0) * radius_outer, 0, 1), color_outer };
			verts[3] = { XMFLOAT4(std::sin(angle0) * radius_outer, std::cos(angle0) * radius_outer, 0, 1), color_outer };
			verts[4] = { XMFLOAT4(std::sin(angle1) * radius_outer, std::cos(angle1) * radius_outer, 0, 1), color_outer };
			verts[5] = { XMFLOAT4(std::sin(angle1) * radius, std::cos(angle1) * radius, 0, 1), color_inner };
		}
		else
		{
			verts[0] = { XMFLOAT4(std::sin(angle0) * radius, 0, std::cos(angle0) * radius, 1), color_inner };
			verts[1] = { XMFLOAT4(std::sin(angle1) * radius, 0, std::cos(angle1) * radius, 1), color_inner };
			verts[2] = { XMFLOAT4(std::sin(angle0) * radius_outer, 0, std::cos(angle0) * radius_outer, 1), color_outer };
			verts[3] = { XMFLOAT4(std::sin(angle0) * radius_outer, 0, std::cos(angle0) * radius_outer, 1), color_outer };
			verts[4] = { XMFLOAT4(std::sin(angle1) * radius_outer, 0, std::cos(angle1) * radius_outer, 1), color_outer };
			verts[5] = { XMFLOAT4(std::sin(angle1) * radius, 0, std::cos(angle1) * radius, 1), color_inner };
		}
		for (auto& x : verts)
		{
			XMStoreFloat4(&x.position, XMVector3Transform(XMLoadFloat4(&x.position), W));
			x.position.w = 1;
		}
		std::memcpy(dst, verts, sizeof(verts));
		dst += sizeof(verts);
	}

	const GPUBuffer* vbs[] = {
		&mem.buffer,
	};
	const uint32_t strides[] = {
		sizeof(Vertex),
	};
	const uint64_t offsets[] = {
		mem.offset,
	};
	device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

	MiscCB sb;
	if (screen_space)
	{
		const XMMATRIX proj = editor->renderPath != nullptr ? editor->renderPath->GetProjection() : canvas.GetProjection();
		XMStoreFloat4x4(&sb.g_xTransform, proj);
	}
	else
	{
		XMStoreFloat4x4(&sb.g_xTransform, camera.GetViewProjection());
	}
	sb.g_xColor = XMFLOAT4(1, 1, 1, 1);
	device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
	device->Draw(vertexCount, 0, cmd);

	device->EventEnd(cmd);

}

PaintToolWindow::MODE PaintToolWindow::GetMode() const
{
	if (!IsVisible())
		return MODE_DISABLED;
	return (MODE)modeComboBox.GetSelectedUserdata();
}

PaintToolWindow::PaintSpace PaintToolWindow::GetPaintSpace() const
{
	return (PaintSpace)spaceComboBox.GetSelectedUserdata();
}

bool PaintToolWindow::IsVertexPaintMode(MODE mode) const
{
	switch (mode)
	{
	case MODE_VERTEXCOLOR:
	case MODE_SCULPTING_ADD:
	case MODE_SCULPTING_SUBTRACT:
	case MODE_SOFTBODY_PINNING:
	case MODE_SOFTBODY_PHYSICS:
	case MODE_HAIRPARTICLE_ADD_TRIANGLE:
	case MODE_HAIRPARTICLE_REMOVE_TRIANGLE:
	case MODE_HAIRPARTICLE_LENGTH:
	case MODE_WIND:
		return true;
	default:
		return false;
	}
}

bool PaintToolWindow::IsScreenSpace() const
{
	return IsVertexPaintMode(GetMode()) && GetPaintSpace() == PaintSpace::Screen;
}

void PaintToolWindow::RefreshRadiusSlider()
{
	const MODE mode = (MODE)modeComboBox.GetSelectedUserdata();
	if (mode == MODE_TEXTURE)
	{
		radiusSlider.SetRange(1, 200);
		radiusSlider.SetValue(texture_paint_radius);
	}
	else if (mode == MODE_TERRAIN_MATERIAL)
	{
		radiusSlider.SetRange(1, 100);
		radiusSlider.SetValue(terrain_paint_radius);
	}
	else if (IsVertexPaintMode(mode) && GetPaintSpace() == PaintSpace::Screen)
	{
		radiusSlider.SetRange(1, 200);
		radiusSlider.SetValue(screen_paint_radius);
	}
	else
	{
		radiusSlider.SetRange(0.01f, 10);
		radiusSlider.SetValue(vertex_paint_radius);
	}
}

void PaintToolWindow::WriteHistoryData(Entity entity, wi::Archive& archive, CommandList cmd)
{
	Scene& scene = editor->GetCurrentScene();

	switch (GetMode())
	{
	case PaintToolWindow::MODE_TEXTURE:
	{
		MaterialComponent* material = scene.materials.GetComponent(entity);
		if (material == nullptr)
			break;

		auto editTexture = GetEditTextureSlot(*material);

		archive << textureSlotComboBox.GetSelected();

		if (history_textureIndex >= history_textures.size())
		{
			history_textures.resize((history_textureIndex + 1) * 2);
		}
		history_textures[history_textureIndex] = editTexture;
		archive << history_textureIndex;
		history_textureIndex++;

		if (cmd.IsValid())
		{
			// Make a copy of texture to edit and replace material resource:
			GraphicsDevice* device = wi::graphics::GetDevice();
			TextureSlot newslot;
			TextureDesc desc = editTexture.texture.GetDesc();
			desc.format = Format::R8G8B8A8_UNORM; // force format to one that is writable by GPU
			desc.bind_flags |= BindFlag::SHADER_RESOURCE | BindFlag::UNORDERED_ACCESS;
			desc.misc_flags = ResourceMiscFlag::TYPED_FORMAT_CASTING;
			device->CreateTexture(&desc, nullptr, &newslot.texture);
			device->SetName(&newslot.texture, "editor.painttool.newslot.texture");
			for (uint32_t i = 0; i < newslot.texture.GetDesc().mip_levels; ++i)
			{
				int subresource_index;
				subresource_index = device->CreateSubresource(&newslot.texture, SubresourceType::SRV, 0, 1, i, 1);
				assert(subresource_index == i);
				subresource_index = device->CreateSubresource(&newslot.texture, SubresourceType::UAV, 0, 1, i, 1);
				assert(subresource_index == i);
			}
			// This part must be AFTER mip level subresource creation:
			int srgb_subresource = -1;
			{
				Format srgb_format = GetFormatSRGB(desc.format);
				newslot.srgb_subresource = device->CreateSubresource(
					&newslot.texture,
					SubresourceType::SRV,
					0, -1,
					0, -1,
					&srgb_format
				);
			}
			wi::renderer::CopyTexture2D(
				newslot.texture, 0, 0, 0,
				editTexture.texture, 0, 0, 0,
				cmd
			); // custom copy with format conversion and decompression capability!

			ReplaceEditTextureSlot(*material, newslot);
		}

	}
	break;
	case PaintToolWindow::MODE_VERTEXCOLOR:
	{
		MeshComponent* mesh = scene.meshes.GetComponent(entity);
		if (mesh == nullptr)
			break;

		archive << mesh->vertex_colors;
	}
	break;
	case PaintToolWindow::MODE_WIND:
	{
		MeshComponent* mesh = scene.meshes.GetComponent(entity);
		if (mesh == nullptr)
			break;

		archive << mesh->vertex_windweights;
	}
	break;
	case PaintToolWindow::MODE_SCULPTING_ADD:
	case PaintToolWindow::MODE_SCULPTING_SUBTRACT:
	{
		MeshComponent* mesh = scene.meshes.GetComponent(entity);
		if (mesh == nullptr)
			break;

		archive << mesh->vertex_positions;
		archive << mesh->vertex_normals;
	}
	break;
	case PaintToolWindow::MODE_SOFTBODY_PINNING:
	case PaintToolWindow::MODE_SOFTBODY_PHYSICS:
	{
		SoftBodyPhysicsComponent* softbody = scene.softbodies.GetComponent(entity);
		if (softbody == nullptr)
			break;

		archive << softbody->weights;
	}
	break;
	case PaintToolWindow::MODE_HAIRPARTICLE_ADD_TRIANGLE:
	case PaintToolWindow::MODE_HAIRPARTICLE_REMOVE_TRIANGLE:
	case PaintToolWindow::MODE_HAIRPARTICLE_LENGTH:
	{
		wi::HairParticleSystem* hair = scene.hairs.GetComponent(entity);
		if (hair == nullptr)
			break;

		archive << hair->vertex_lengths;
	}
	break;
	case PaintToolWindow::MODE_TERRAIN_MATERIAL:
		{
			bool found = false;
			for (size_t i = 0; i < scene.terrains.GetCount() && !found; ++i)
			{
				wi::terrain::Terrain& terrain = scene.terrains[i];
				for (auto& chunk : terrain.chunks)
				{
					auto& chunk_data = chunk.second;
					if (chunk_data.entity == entity)
					{
						found = true;
						archive << terrain_material_layer;
						archive << chunk_data.blendmap_layers.size();
						for (size_t l = terrain_material_layer; l < chunk_data.blendmap_layers.size(); ++l)
						{
							archive << chunk_data.blendmap_layers[l].pixels;
						}
						break;
					}
				}
			}
		}
		break;
	default:
		assert(0);
		break;
	}
}
void PaintToolWindow::RecordHistory(Entity entity, CommandList cmd)
{
	const bool start = entity != INVALID_ENTITY;
	if (start)
	{
		if (historyStartDatas.find(entity) != historyStartDatas.end())
			return; // already saved start data
		WriteHistoryData(entity, historyStartDatas[entity], cmd);
	}
	else if(!historyStartDatas.empty() && strokes.empty())
	{
		currentHistory = &editor->AdvanceHistory();
		wi::Archive& archive = *currentHistory;
		archive << EditorComponent::HISTORYOP_PAINTTOOL;
		archive << (uint32_t)GetMode();
		archive << historyStartDatas.size();
		for (auto& x : historyStartDatas)
		{
			archive << x.first; // archive <- entity
		}
		size_t undo_jump = archive.WriteUnknownJumpPosition();
		for (auto& x : historyStartDatas)
		{
			archive << x.second; // archive <- data
		}
		archive.PatchUnknownJumpPosition(undo_jump);
		for (auto& x : historyStartDatas)
		{
			WriteHistoryData(x.first, archive);
		}
		historyStartDatas.clear();
	}
}
void PaintToolWindow::ConsumeHistoryOperation(wi::Archive& archive, bool undo)
{
	MODE historymode;
	archive >> (uint32_t&)historymode;

	wi::vector<Entity> entities;
	archive >> entities;

	uint64_t jump_pos = 0;
	archive >> jump_pos;
	if (!undo)
	{
		archive.Jump(jump_pos);
	}

	modeComboBox.SetSelectedByUserdata(historymode);

	Scene& scene = editor->GetCurrentScene();

	for (auto& entity : entities)
	{
		switch (historymode)
		{
		case PaintToolWindow::MODE_TEXTURE:
		{
			MaterialComponent* material = scene.materials.GetComponent(entity);
			if (material == nullptr)
				break;

			int slot;
			archive >> slot;
			size_t textureindex;
			archive >> textureindex;

			textureSlotComboBox.SetSelected(slot);
			history_textureIndex = textureindex;
			ReplaceEditTextureSlot(*material, history_textures[history_textureIndex]);

		}
		break;
		case PaintToolWindow::MODE_VERTEXCOLOR:
		{
			MeshComponent* mesh = scene.meshes.GetComponent(entity);
			if (mesh == nullptr)
				break;

			MeshComponent archive_mesh;
			archive >> archive_mesh.vertex_colors;

			mesh->vertex_colors = archive_mesh.vertex_colors;

			mesh->CreateRenderData();
		}
		break;
		case PaintToolWindow::MODE_WIND:
		{
			MeshComponent* mesh = scene.meshes.GetComponent(entity);
			if (mesh == nullptr)
				break;

			MeshComponent archive_mesh;
			archive >> archive_mesh.vertex_windweights;

			mesh->vertex_windweights = archive_mesh.vertex_windweights;

			mesh->CreateRenderData();
		}
		break;
		case PaintToolWindow::MODE_SCULPTING_ADD:
		case PaintToolWindow::MODE_SCULPTING_SUBTRACT:
		{
			MeshComponent* mesh = scene.meshes.GetComponent(entity);
			if (mesh == nullptr)
				break;

			MeshComponent archive_mesh;
			archive >> archive_mesh.vertex_positions;
			archive >> archive_mesh.vertex_normals;

			mesh->vertex_positions = archive_mesh.vertex_positions;
			mesh->vertex_normals = archive_mesh.vertex_normals;

			mesh->CreateRenderData();

			if (mesh->bvh.IsValid())
			{
				mesh->BuildBVH();
			}

			// refresh terrain heightmap in case this mesh was a terrain chunk:
			for (size_t i = 0; i < scene.terrains.GetCount(); ++i)
			{
				wi::terrain::Terrain& terrain = scene.terrains[i];
				for (auto& it : terrain.chunks)
				{
					wi::terrain::ChunkData& chunk_data = it.second;
					if (chunk_data.entity == entity)
					{
						for (size_t v = 0; v < chunk_data.heightmap_data.size(); ++v)
						{
							chunk_data.heightmap_data[v] = uint16_t(wi::math::InverseLerp(terrain.bottomLevel, terrain.topLevel, mesh->vertex_positions[v].y) * 65535);
						}
						chunk_data.heightmap = {};
						terrain.CreateChunkRegionTexture(chunk_data);
						break;
					}
				}
			}
		}
		break;
		case PaintToolWindow::MODE_SOFTBODY_PINNING:
		case PaintToolWindow::MODE_SOFTBODY_PHYSICS:
		{
			SoftBodyPhysicsComponent* softbody = scene.softbodies.GetComponent(entity);
			if (softbody == nullptr)
				break;

			SoftBodyPhysicsComponent archive_softbody;
			archive >> archive_softbody.weights;

			softbody->weights = archive_softbody.weights;
			softbody->Reset();
		}
		break;
		case PaintToolWindow::MODE_HAIRPARTICLE_ADD_TRIANGLE:
		case PaintToolWindow::MODE_HAIRPARTICLE_REMOVE_TRIANGLE:
		case PaintToolWindow::MODE_HAIRPARTICLE_LENGTH:
		{
			wi::HairParticleSystem* hair = scene.hairs.GetComponent(entity);
			if (hair == nullptr)
				break;

			wi::HairParticleSystem archive_hair;
			archive >> archive_hair.vertex_lengths;

			hair->vertex_lengths = archive_hair.vertex_lengths;

			hair->_flags |= wi::HairParticleSystem::REBUILD_BUFFERS;
		}
		break;
		case PaintToolWindow::MODE_TERRAIN_MATERIAL:
		{
			for (size_t i = 0; i < scene.terrains.GetCount(); ++i)
			{
				wi::terrain::Terrain& terrain = scene.terrains[i];
				for (auto& chunk : terrain.chunks)
				{
					auto& chunk_data = chunk.second;
					if (chunk_data.entity == entity)
					{
						archive >> terrain_material_layer;
						size_t count = 0;
						archive >> count;
						chunk_data.blendmap_layers.resize(count);
						for (size_t l = terrain_material_layer; l < count; ++l)
						{
							archive >> chunk_data.blendmap_layers[l].pixels;
						}
						chunk_data.blendmap = {};
						if (chunk_data.vt != nullptr)
						{
							chunk_data.vt->invalidate();
						}
						break;
					}
				}
			}
		}
		break;
		default:
			assert(0);
			break;
		}
	}
}
PaintToolWindow::TextureSlot PaintToolWindow::GetEditTextureSlot(const MaterialComponent& material, int* uvset)
{
	uint64_t sel = textureSlotComboBox.GetItemUserData(textureSlotComboBox.GetSelected());
	if (!material.textures[sel].resource.IsValid())
	{
		return {};
	}
	if (uvset)
		*uvset = material.textures[sel].uvset;
	TextureSlot retVal;
	retVal.texture = material.textures[sel].resource.GetTexture();
	retVal.srgb_subresource = material.textures[sel].resource.GetTextureSRGBSubresource();
	return retVal;
}
void PaintToolWindow::ReplaceEditTextureSlot(wi::scene::MaterialComponent& material, const TextureSlot& textureslot)
{
	uint64_t sel = textureSlotComboBox.GetItemUserData(textureSlotComboBox.GetSelected());
	material.textures[sel].resource.SetTexture(textureslot.texture, textureslot.srgb_subresource);
	material.SetDirty();
}

void PaintToolWindow::ResizeLayout()
{
	wi::gui::Window::ResizeLayout();

	layout.margin_left = 110;

	layout.add(modeComboBox);
	layout.add(spaceComboBox);
	layout.add_fullwidth(infoLabel);
	layout.add_fullwidth(colorPicker);
	layout.add(radiusSlider);
	layout.add(amountSlider);
	layout.add(smoothnessSlider);
	layout.add(spacingSlider);
	layout.add(rotationSlider);
	layout.add(stabilizerSlider);
	layout.add_right(wireCheckBox, backfaceCheckBox);
	layout.add_right(terrainCheckBox, alphaCheckBox, pressureCheckBox);
	layout.add(textureSlotComboBox);
	layout.add(brushShapeComboBox);
	layout.add(axisCombo);
	layout.add(saveTextureButton);
	layout.add_right(brushTextureButton);
	layout.add_right(revealTextureButton);

	if (GetMode() == MODE_TERRAIN_MATERIAL)
	{
		Scene& scene = editor->GetCurrentScene();
		if (scene.terrains.GetCount() > 0)
		{
			const wi::terrain::Terrain& terrain = scene.terrains[0];

			wi::gui::Theme theme;
			theme.image.CopyFrom(sprites[wi::gui::IDLE].params);
			theme.image.background = false;
			theme.image.blendFlag = wi::enums::BLENDMODE_ALPHA;
			theme.font.CopyFrom(font.params);
			theme.shadow_color = wi::Color::lerp(theme.font.color, wi::Color::Transparent(), 0.25f);
			theme.tooltipFont.CopyFrom(tooltipFont.params);
			theme.tooltipImage.CopyFrom(tooltipSprite.params);

			const float preview_size = 100;
			const float border = 20 * preview_size / 100.0f;
			int cells = std::max(1, int(GetWidgetAreaSize().x / (preview_size + border)));
			float offset_y = layout.y + border;

			for (size_t i = 0; i < terrain_material_buttons.size(); ++i)
			{
				Entity entity = terrain.materialEntities[i];

				wi::gui::Button& button = terrain_material_buttons[i];

				button.SetTheme(theme);
				button.SetColor(wi::Color::White());
				button.SetColor(wi::Color(255, 255, 255, 150), wi::gui::IDLE);
				button.SetShadowRadius(0);

				if (terrain_material_layer == i)
				{
					button.SetColor(wi::Color::White());
					button.SetShadowRadius(3);
				}

				MaterialComponent* material = scene.materials.GetComponent(entity);
				if (material != nullptr)
				{
					// find first good texture that we can show:
					button.SetImage({});
					for (auto& slot : material->textures)
					{
						if (slot.resource.IsValid())
						{
							button.SetImage(slot.resource);
							break;
						}
					}
				}

				const NameComponent* name = scene.names.GetComponent(entity);
				if (name != nullptr)
				{
					button.SetTooltip(name->name);
				}
				button.font.params.h_align = wi::font::WIFALIGN_CENTER;
				button.font.params.v_align = wi::font::WIFALIGN_BOTTOM;

				button.SetSize(XMFLOAT2(preview_size, preview_size));
				button.SetPos(XMFLOAT2((i % cells) * (preview_size + border) + border, offset_y));
				if ((i % cells) == (cells - 1))
				{
					offset_y += preview_size + border;
				}
			}
		}
	}
}

void PaintToolWindow::RecreateTerrainMaterialButtons()
{
	if (editor == nullptr)
		return;

	const wi::scene::Scene& scene = editor->GetCurrentScene();
	if (scene.terrains.GetCount() == 0)
		return;
	const wi::terrain::Terrain& terrain = scene.terrains[0];

	for (auto& x : terrain_material_buttons)
	{
		RemoveWidget(&x);
	}
	terrain_material_buttons.resize(terrain.materialEntities.size());

	for (size_t i = 0; i < terrain.materialEntities.size(); ++i)
	{
		Entity entity = terrain.materialEntities[i];

		wi::gui::Button& button = terrain_material_buttons[i];
		button.Create("");
		AddWidget(&button);
		button.SetText("");
		button.SetTooltip("");

		button.OnClick([i, this](wi::gui::EventArgs args) {
			terrain_material_layer = i;
		});
	}

	ResizeLayout();
}
