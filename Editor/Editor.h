#pragma once
#include "Translator.h"
#include <map>
#include "wiScene_BindLua.h"
#include "ComponentsWindow.h"
#include "ProfilerWindow.h"
#include "ContentBrowserWindow.h"
#include "PrefabLibrary.h"
#include "ProjectCreatorWindow.h"
#include "ThemeEditorWindow.h"
#include "GraphicsWindow.h"
#include "CameraWindow.h"
#include "MaterialPickerWindow.h"
#include "PaintToolWindow.h"
#include "GeneralWindow.h"
#include "IconDefinitions.h"

class Editor;
class EditorComponent : public wi::RenderPath2D
{
public:
	Editor* main = nullptr;

	wi::gui::Button newSceneButton;
	wi::gui::ComboBox sceneListCombo;
	int firstVisibleScene = 0;

	wi::gui::ComboBox newEntityCombo;

	wi::gui::Button translateButton;
	wi::gui::Button rotateButton;
	wi::gui::Button scaleButton;
	wi::gui::Button localGlobalButton;

	wi::gui::Button physicsButton;

	wi::gui::Button dummyButton;
	bool dummy_enabled = false;
	bool dummy_male = false;
	XMFLOAT3 dummy_pos = XMFLOAT3(0, 0, 0);

	bool drive_mode = false;
	float drive_cam_dist_next = 7;
	float drive_cam_dist = drive_cam_dist_next;
	float drive_orbit_horizontal = 0;
	float drive_steering_smoothed = 0;

	wi::gui::Button navtestButton;
	bool navtest_enabled = false;
	wi::scene::PickResult navtest_start_pick;
	wi::scene::PickResult navtest_goal_pick;
	wi::PathQuery navtest_pathquery;

	wi::gui::Button playButton;
	wi::gui::Button stopButton;
	wi::gui::Button projectCreatorButton;

	wi::gui::Button saveButton;
	wi::gui::Button openButton;
	wi::gui::Button contentBrowserButton;
	wi::gui::Button logButton;
	wi::gui::Button profilerButton;
	wi::gui::Button cinemaButton;
	wi::gui::Button fullscreenButton;
	wi::gui::Button bugButton;
	wi::gui::Button aboutButton;
	wi::gui::Button exitButton;
	wi::gui::Window aboutWindow;
	wi::gui::Label aboutLabel;

	ComponentsWindow componentsWnd;
	ProfilerWindow profilerWnd;
	ContentBrowserWindow contentBrowserWnd;
	PrefabLibraryWindow prefabLibrary;
	ProjectCreatorWindow projectCreatorWnd;
	ThemeEditorWindow themeEditorWnd;
	wi::gui::Window topmenuWnd;

	wi::gui::Button generalButton;
	wi::gui::Button graphicsButton;
	wi::gui::Button cameraButton;
	wi::gui::Button materialsButton;
	wi::gui::Button paintToolButton;

	wi::gui::ComboBox guiScalingCombo;

	bool is_2D_mode = false;
	wi::gui::Button is2DModeButton;

	GeneralWindow generalWnd;
	GraphicsWindow graphicsWnd;
	CameraWindow cameraWnd;
	MaterialPickerWindow materialPickerWnd;
	PaintToolWindow paintToolWnd;

	wi::primitive::Ray pickRay;
	wi::physics::PickDragOperation physicsDragOp;

	std::unique_ptr<wi::RenderPath3D> renderPath;
	wi::RenderPath3D_PathTracing* pathtracer = nullptr; // This is not lifetime managing pointer, it will view renderPath if it's path tracing
	wi::graphics::Texture gui_background_effect;
	const wi::graphics::Texture* GetGUIBlurredBackground() const override { return renderPath->GetGUIBlurredBackground(); }

	void ResizeBuffers() override;
	void ResizeLayout() override;
	void Load() override;
	void Start() override;
	void PreUpdate() override;
	void FixedUpdate() override;
	void Update(float dt) override;
	void PostUpdate() override;
	void PreRender() override;
	void Render() const override;
	void Compose(wi::graphics::CommandList cmd) const override;

	wi::graphics::Viewport viewport3D;
	wi::primitive::Hitbox2D viewport3D_hitbox;
	void ResizeViewport3D();

	bool camControlStart = true;
	XMFLOAT4 originalMouse = XMFLOAT4(0, 0, 0, 0);
	XMFLOAT4 currentMouse = XMFLOAT4(0, 0, 0, 0);

	bool cinema_mode_saved_debugEnvProbes = false;
	bool cinema_mode_saved_debugCameras = false;
	bool cinema_mode_saved_debugColliders = false;
	bool cinema_mode_saved_debugEmitters = false;
	bool cinema_mode_saved_debugForceFields = false;
	bool cinema_mode_saved_debugOceanExclusions = false;
	bool cinema_mode_saved_debugBoneLines = false;
	bool cinema_mode_saved_debugPartitionTree = false;
	bool cinema_mode_saved_debugSprings = false;
	bool cinema_mode_saved_gridHelper = false;

	enum EDITORSTENCILREF
	{
		EDITORSTENCILREF_CLEAR = 0x00,
		EDITORSTENCILREF_HIGHLIGHT_OBJECT = 0x01,
		EDITORSTENCILREF_HIGHLIGHT_MATERIAL = 0x02,
		EDITORSTENCILREF_LAST = 0x0F,
	};
	wi::graphics::Texture rt_selectionOutline_MSAA;
	wi::graphics::Texture rt_selectionOutline[2];
	wi::graphics::Texture rt_dummyOutline;
	float outlineTimer = 0;
	const XMFLOAT4 selectionColor = XMFLOAT4(1, 0.6f, 0, 1);
	const XMFLOAT4 selectionColor2 = XMFLOAT4(0, 1, 0.6f, 0.35f);
	wi::Color inactiveEntityColor = wi::Color::fromFloat4(XMFLOAT4(1, 1, 1, 0.5f));
	wi::Color hoveredEntityColor = wi::Color::fromFloat4(XMFLOAT4(1, 1, 1, 1));
	wi::Color backgroundEntityColor = wi::Color::Black();
	wi::Color dummyColor = wi::Color::White();

	wi::graphics::Texture rt_metadataDummies_MSAA;
	wi::graphics::Texture rt_metadataDummies;

	const wi::Color springDebugColor = wi::Color(255, 70, 165, 255);
	const wi::Color ikDebugColor = wi::Color(49, 190, 103, 255);

	wi::graphics::Texture editor_depthbuffer;
	wi::graphics::Texture editor_rendertarget;

	Translator translator;
	wi::scene::PickResult hovered;
	bool inspector_mode = false;
	wi::ecs::Entity grass_interaction_entity = wi::ecs::INVALID_ENTITY;
	wi::ecs::Entity spring_interaction_entity = wi::ecs::INVALID_ENTITY;
	wi::ecs::Entity deform_interaction_entity = wi::ecs::INVALID_ENTITY;
	void StopInteractions();

	void ClearSelected();
	void AddSelected(wi::ecs::Entity entity, bool allow_refocus = true);
	void AddSelected(const wi::scene::PickResult& picked, bool allow_refocus = true);
	bool IsSelected(wi::ecs::Entity entity) const;
	bool selectAll = false;
	wi::unordered_set<wi::ecs::Entity> selectAllStorage;

	bool bone_picking = false;
	void CheckBonePickingEnabled();
	wi::unordered_map<wi::ecs::Entity, wi::primitive::Capsule> bone_picking_items;

	void UpdateDynamicWidgets();
	void UpdateLocalGlobalButton();

	wi::Archive clipboard;

	enum HistoryOperationType
	{
		HISTORYOP_TRANSLATOR,		// translator interaction
		HISTORYOP_SELECTION,		// selection changed
		HISTORYOP_EMPTY_PARENT,
		HISTORYOP_ADD,				// entity added
		HISTORYOP_DELETE,			// entity removed
		HISTORYOP_COMPONENT_DATA,	// generic component data changed
		HISTORYOP_PAINTTOOL,		// paint tool interaction
		HISTORYOP_ADD_TO_SPLINE,	// Spline node added
		HISTORYOP_LOCAL_TRANSFORMS,
		HISTORYOP_NONE
	};

	void RecordSelection(wi::Archive& archive) const;
	void RecordEntity(wi::Archive& archive, wi::ecs::Entity entity);
	void RecordEntity(wi::Archive& archive, const wi::vector<wi::ecs::Entity>& entities);

	void ResetHistory();
	wi::Archive& AdvanceHistory(bool scene_unchanged = false);
	void ConsumeHistoryOperation(bool undo);

	wi::vector<std::string> recentFilenames;
	size_t maxRecentFilenames = 10;
	wi::vector<std::string> recentFolders;
	size_t maxRecentFolders = 8;
	void RegisterRecentlyUsed(std::string filename);

	void Open(std::string filename);
	void DropFile(const std::string& filename);
	void Save(const std::string& filename);
	void SaveAs();
	static bool IsPrefabFile(const std::string& path);
	bool SavePrefab(const std::string& filename, const wi::vector<wi::ecs::Entity>& selection);
	void SavePrefabAs();
	wi::ecs::Entity PlacePrefab(const std::string& filename, const XMFLOAT3& position, const XMFLOAT4* rotation = nullptr);
	void BeginPrefabPlacement(const std::string& file, bool dragging);
	void PreviewPrefab(const wi::primitive::Ray& ray, bool commit);
	bool prefabGrid = false;
	bool prefabBounds = false;
	bool prefabAlign = false;
	bool prefabDragging = false;
	float prefabYaw = 0;
	std::string pendingPrefab;
	enum class PrefabAction { Refresh, Reload, Revert, Apply, Unpack, UnpackAll, ToggleAuto, Open, Variant, Restore, Relink, Replace, SelectAll, Locate, Dependencies };
	void PreloadPrefab(const std::string& filename);
	struct PrefabCacheEntry;
	std::map<std::string, std::shared_ptr<PrefabCacheEntry>> prefabCache;
	bool ReplacePrefabs(const wi::vector<wi::ecs::Entity>& roots, const std::string& file, bool preserve = true);
	void ChooseReplacement(wi::ecs::Entity root, bool relink);
	bool BackupPrefabFile(const std::string& path);
	void ShowPrefabDependencies(wi::ecs::Entity root);
	void SelectPrefabInstances(wi::ecs::Entity root);
	void OpenPrefabSource(const std::string& filename);
	void UpdatePrefabTools(float dt);
	void UpdatePrefabParameters();
	bool SetPrefabParameter(wi::ecs::Entity id, const std::string& field, float value, bool toggleExposure = false);
	wi::graphics::Texture RenderPrefabThumbnail(wi::scene::Scene& scene, bool isolate = true, float yaw = 0, float zoom = 1);
	wi::ecs::Entity PrefabRoot(wi::ecs::Entity entity) const;
	bool EditPrefab(wi::ecs::Entity root, PrefabAction action, const std::string& property = "", const std::string& variant = "");
	void UpdatePrefabs(float dt);
	wi::Color GetPrefabColor(wi::ecs::Entity root) const;
	void SaveVariantAs(wi::ecs::Entity root);
	bool PreparePrefab(wi::scene::Scene& scene, const std::string& filename);
	float prefabTimer = 0;
	struct PrefabWatch
	{
		std::string source;
		std::map<std::string, int64_t> files;
		std::string error;
	};

	bool deleting = false;
	bool save_in_progress = false;

	wi::graphics::Texture CreateThumbnail(wi::graphics::Texture texture, uint32_t target_width, uint32_t target_height, bool mipmaps = false) const;
	bool SetupThumbnailCamera(wi::RenderPath3D& thumbnailRenderPath, bool requireSingleRoot, float yaw, float zoom);
	wi::scene::CameraComponent thumbnail_saved_camera;

	std::string save_text_message = "";
	std::string save_text_filename = "";
	float save_text_alpha = 0; // seconds until save text disappears
	wi::Color save_text_color = wi::Color::White();
	void PostSaveText(const std::string& message, const std::string& filename = "", float time_seconds = 4);

	bool screenshot = false;
	bool screenshot_nogui = false;
	bool screenshot_alpha = false;
	bool screenshot_alpha_selection = false;

	std::string last_script_path;

	struct EditorScene
	{
		uint64_t id = 0; // unique ID for scene tabs
		std::string path;
		std::map<wi::ecs::Entity, PrefabWatch> prefabWatches;
		std::vector<uint64_t> prefabBreadcrumbs;
		int64_t prefabEditStamp = 0;
		float prefabSaveDelay = 0;
		int prefabEditHistory = -1;
		bool prefabAutoSave = false;
		wi::scene::Scene scene;
		XMFLOAT3 cam_move = {};
		wi::scene::CameraComponent camera;
		wi::scene::TransformComponent camera_transform;
		wi::scene::TransformComponent camera_target;
		wi::vector<wi::Archive> history;
		int historyPos = -1;
		bool has_unsaved_changes = false;
		bool untitled_camera_reset_once = false;
		wi::gui::Button tabSelectButton;
		wi::gui::Button tabCloseButton;
	};
	wi::vector<std::unique_ptr<EditorScene>> scenes;
	uint64_t next_scene_id = 1;
	int current_scene = 0;
	EditorScene& GetCurrentEditorScene() { return *scenes[current_scene].get(); }
	const EditorScene& GetCurrentEditorScene() const { return *scenes[current_scene].get(); }
	wi::scene::Scene& GetCurrentScene() { return scenes[current_scene].get()->scene; }
	const wi::scene::Scene& GetCurrentScene() const { return scenes[current_scene].get()->scene; }
	// Find EditorScene by ID, returns pointer or nullptr if not found (e.g., tab was closed)
	EditorScene* FindEditorSceneByID(uint64_t id) const;
	// Get or create an EditorScene for content loading: returns the scene with given ID, or creates a new one if not found
	EditorScene& GetOrCreateEditorSceneForLoading(uint64_t target_scene_id);
	void SetCurrentScene(int index);
	void RefreshSceneList();
	void CreateEmptyParent();
	void NewScene();

	bool CheckUnsavedChanges(int scene_index = -1);

	void FocusCameraOnSelected();

	void ReloadTerrainProps();

	XMFLOAT3 GetPositionInFrontOfCamera() const;
	void AddOceanExclusion(float water_height);

	wi::Localization default_localization;
	wi::Localization current_localization;
	void SetDefaultLocalization();
	void SetLocalization(wi::Localization& loc);
	void ReloadLanguage();

	void Set2DMode(bool value);

	float GetCameraFocusDistance();

	struct FontData
	{
		std::string name;
		wi::vector<uint8_t> filedata;
	};
	wi::vector<FontData> font_datas;

	wi::jobsystem::context loadmodel_workload;
	wi::SpriteFont loadmodel_font;
	wi::SpriteFont terrain_generation_font;
	float terrain_generation_font_timeout = 0;

	wi::TrailRenderer spline_renderer;
};

class Editor : public wi::Application
{
public:
	EditorComponent renderComponent;
	wi::config::File config;
	bool exit_requested = false;

	void Initialize() override;

	void HotReload();

	bool KeepRunning();

	void SaveWindowSize();

	void Exit() override;

	~Editor() override
	{
		if (!IsScriptReplacement()) // editor config is not saved by script replaced executable
		{
			config.Commit();
		}
	}
};

// Additional localizations that are outside the GUI can be defined here:
enum class EditorLocalization
{
	// Top menu:
	Save,
	Open,
	Backlog,
	Profiler,
	__REMOVED_Cinema,
	FullScreen,
	Windowed,
	BugReport,
	About,
	Exit,
	UntitledScene,
	ContentBrowser,

	Count
};
static const char* EditorLocalizationStrings[] = {
	// Top menu:
	"Save",
	"Open",
	"Backlog",
	"Profiler",
	"Cinema",
	"Full screen",
	"Windowed",
	"Bug report",
	"About",
	"Exit",
	"Untitled scene",
	"Content",
};
static_assert(arraysize(EditorLocalizationStrings) == size_t(EditorLocalization::Count));

struct ApplicationExeCustomization
{
	char name_padded[120];
	wi::Color font_color; // color of backlog font (startup text)
	wi::Color background_color; // color of startup background behind startup text
};
extern ApplicationExeCustomization exe_customization;
