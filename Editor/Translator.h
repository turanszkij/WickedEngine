#pragma once

class Translator
{
private:
	bool dragging = false;
	bool dragStarted = false;
	bool dragEnded = false;
	XMFLOAT3 intersection_start = XMFLOAT3(0, 0, 0);
	XMFLOAT3 axis = XMFLOAT3(1, 0, 0);
	XMFLOAT4 drag_plane = XMFLOAT4(0, 0, 0, 0);
	float angle = 0;
	float angle_start = 0;
	bool has_selected_transform = false;
	wi::vector<uint64_t> temp_filters;
	wi::vector<wi::ecs::Entity> selectedWithHierarchy; // all the selected entities and their descendants

	// Scaling box around the selection, it is in box space which is rotated by box_rotation:
	XMFLOAT3 box_min = XMFLOAT3(0, 0, 0);
	XMFLOAT3 box_max = XMFLOAT3(0, 0, 0);
	XMFLOAT3 box_min_start = XMFLOAT3(0, 0, 0);
	XMFLOAT3 box_max_start = XMFLOAT3(0, 0, 0);
	XMFLOAT3 box_anchor = XMFLOAT3(0, 0, 0); // fixed point of the scaling
	XMFLOAT3 box_scale = XMFLOAT3(1, 1, 1);
	XMFLOAT3X3 box_rotation = XMFLOAT3X3(1, 0, 0, 0, 1, 0, 0, 0, 1);
	bool box_flat[3] = {}; // axes where the selection has no extent
	int box_handle = -1; // hovered or dragged handle, 26 handles indexed by direction in a 3x3x3 grid (center is not used)
	static constexpr int box_handle_count = 27;
	static constexpr int box_handle_center = 13;
	static XMINT3 GetBoxHandleDirection(int handle) { return XMINT3(handle / 9 - 1, (handle / 3) % 3 - 1, handle % 3 - 1); }
	enum BOX_ELEMENT
	{
		BOX_ELEMENT_NONE,
		BOX_ELEMENT_CORNER, // point
		BOX_ELEMENT_EDGE, // line segment
		BOX_ELEMENT_FACE, // rectangle
	};
	BOX_ELEMENT GetBoxElement(int handle) const; // what the handle looks like, in 2D the box is seen from the front, so XY sides look like edges and Z edges look like corners
	void UpdateBox();
	XMVECTOR GetBoxHandlePosition(int handle) const; // world space
	void GetBoxEdge(int handle, XMVECTOR& A, XMVECTOR& B) const; // world space line segment of an edge element
	void GetBoxFace(int handle, XMVECTOR corners[4]) const; // world space rectangle of a face element
	float GetBoxHandleSize(const XMVECTOR& position, const wi::scene::CameraComponent& camera) const; // corner circle radius, constant size on screen
	bool IsCameraInsideBox(const wi::scene::CameraComponent& camera) const;
	bool IsBoxSideFacingCamera(int axis, int sign, const wi::scene::CameraComponent& camera) const;
	bool IsBoxHandleVisible(int handle, const wi::scene::CameraComponent& camera) const; // not hidden behind the box sides that face the camera
public:

	void Update(const wi::scene::CameraComponent& camera, const XMFLOAT4& currentMouse, const wi::Canvas& canvas);
	void Draw(const wi::scene::CameraComponent& camera, const XMFLOAT4& currentMouse, wi::graphics::CommandList cmd) const;

	// Attach selection to translator temporarily
	void PreTranslate();
	// Apply translator to selection
	void PostTranslate() const;

	wi::scene::Scene* scene = nullptr;
	wi::scene::TransformComponent transform;
	wi::vector<wi::scene::PickResult> selected; // all the selected picks
	wi::unordered_set<wi::ecs::Entity> selectedEntitiesLookup; // fast lookup for selected entities
	wi::vector<wi::ecs::Entity> selectedEntitiesNonRecursive; // selected entities that don't contain entities that would be included in recursive iterations

	float scale_snap = 1;
	float rotate_snap = XM_PIDIV4;
	float translate_snap = 1;
	float tool_opacity = 1;
	float tool_darken_negative_axes = 1;
	float tool_scale = 1.0f;
	float tool_thickness = 1.0f;

	enum TRANSLATOR_STATE
	{
		TRANSLATOR_IDLE,
		TRANSLATOR_X,
		TRANSLATOR_Y,
		TRANSLATOR_Z,
		TRANSLATOR_XY,
		TRANSLATOR_XZ,
		TRANSLATOR_YZ,
		TRANSLATOR_XYZ,
	} state = TRANSLATOR_IDLE;

	XMMATRIX GetMirrorMatrix(TRANSLATOR_STATE state, const wi::scene::CameraComponent& camera) const;
	void WriteAxisText(TRANSLATOR_STATE axis, const wi::scene::CameraComponent& camera, char* text) const;

	float dist = 1;

	bool isTranslator = true;
	bool isScalator = false;
	bool isRotator = false;
	bool isLocalSpace = false;
	bool is2D = false;
	bool IsEnabled() const { return isTranslator || isRotator || isScalator; }
	XMMATRIX GetLocalRotation() const;
	void SetEnabled(bool value)
	{
		if (value && !IsEnabled())
		{
			isTranslator = true;
		}
		else if (!value && IsEnabled())
		{
			isTranslator = false;
			isScalator = false;
			isRotator = false;
		}
	}


	// Check if the drag started in this exact frame
	bool IsDragStarted() const { return dragStarted; };
	// Check if the drag ended in this exact frame
	bool IsDragEnded() const { return dragEnded; };

	bool IsInteracting() const { return state != TRANSLATOR_IDLE; }

	wi::scene::TransformComponent transform_start;
	wi::vector<XMFLOAT4X4> matrices_start;
	wi::vector<XMFLOAT4X4> matrices_current;
};

