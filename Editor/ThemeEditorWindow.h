#pragma once
class EditorComponent;

class ThemeEditorWindow : public wi::gui::Window
{
public:
	void Create(EditorComponent* editor);

	EditorComponent* editor = nullptr;

	wi::gui::TextInputField nameInput;

	wi::gui::Button idleButton;
	wi::gui::Button focusButton;
	wi::gui::Button backgroundButton;
	wi::gui::Button shadowButton;
	wi::gui::Button fontButton;
	wi::gui::Button fontShadowButton;
	wi::gui::Button gradientButton;
	wi::gui::Button waveButton;

	wi::gui::ColorPicker colorpicker;

	wi::gui::Button imageButton;
	wi::gui::Button imageClearButton;
	wi::gui::Slider imageSlider;

	wi::gui::Button fontFileButton;
	wi::gui::Button fontClearButton;

	wi::gui::Button saveButton;
	wi::gui::Button revertButton;
	wi::gui::Button deleteButton;

	wi::Color idleColor;
	wi::Color focusColor;
	wi::Color backgroundColor;
	wi::Color shadowColor;
	wi::Color fontColor;
	wi::Color fontShadowColor;
	wi::Color gradientColor;
	wi::Color waveColor;

	wi::Resource imageResource;
	std::string imageResourceName;

	wi::Resource fontResource;
	std::string fontResourceName;

	enum class ColorPickerMode
	{
		None,
		Idle,
		Focus,
		Background,
		Shadow,
		Font,
		FontShadow,
		Gradient,
		Wave,
	} mode;
	void UpdateColorPickerMode();

	void Update(const wi::Canvas& canvas, float dt) override;
	void ResizeLayout() override;
};

