// UNBOUND and Video use separate instances of the game's VideoSettingsPC template.
// Only its four real graphics controls can carry a preset into the game.
#include "../core/script.h"
#include "preset_upgrade.h"
#include "../render/city_api.h"
#include "../render/smoothing.h"
#include "../render/city_status.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <string>
#include <vector>
#ifndef UB_MENU_TEST
#include <unknwn.h>
#endif

namespace {
struct Choice { const char* value; const wchar_t* caption; };
constexpr Choice limits[] = {
    {"0", L"None"}, {"60", L"60"}, {"120", L"120"}, {"144", L"144"}, {"165", L"165"},
    {"240", L"240"}, {"360", L"360"}, {"480", L"480"}, {"500", L"500"}
};
constexpr Choice soundModes[] = {{"0", L"Original"}, {"1", L"On"}};
constexpr Choice toggle[] = {{"0", L"Off"}, {"1", L"On"}};
constexpr Choice mouseSmoothing[] = {{"auto", L"Automatic"}, {"0", L"Off"}, {"1", L"On"}};
constexpr Choice smoothingMethods[] = {
    {"0", L"Off"}, {"1", L"SMAA"}, {"3", L"FSR 3.1"}, {"4", L"FSR 4"}, {"5", L"DLSS"}, {"6", L"XeSS"}
};
constexpr Choice targets[] = {
    {"0", L"Off"}, {"60", L"60"}, {"120", L"120"}, {"144", L"144"}, {"240", L"240"},
    {"360", L"360"}, {"500", L"500"}, {"700", L"700"}, {"1000", L"1000"}
};
constexpr Choice sizes[] = {{"50", L"50%"}, {"60", L"60%"}, {"67", L"67%"}, {"75", L"75%"}, {"85", L"85%"}, {"100", L"100%"}};
constexpr Choice backends[] = {{"dxvk", L"Vulkan"}, {"native", L"Direct3D 9"}};
constexpr Choice engineRates[] = {{"0", L"Every frame"}, {"62", L"Original (62 Hz)"}};
constexpr Choice effects[] = {{"62", L"62 a second"}, {"125", L"125 a second"}, {"250", L"250 a second"}, {"0", L"Every frame"}};
constexpr Choice prompts[] = {{"follow", L"Follow device"}, {"keyboard", L"Keyboard"}, {"controller", L"Xbox"}, {"playstation", L"PlayStation"}};
constexpr Choice controllerFeel[] = {{"2", L"Full"}, {"1", L"Rumble only"}, {"0", L"Off"}};
constexpr Choice radioModes[] = {{"0", L"Off"}, {"1", L"Both"}, {"2", L"Controller only"}};
constexpr Choice radioVolumes[] = {{"25", L"25%"}, {"50", L"50%"}, {"75", L"75%"}, {"100", L"100%"}, {"125", L"125%"}, {"150", L"150%"}, {"200", L"200%"}};
constexpr Choice stickDeadZones[] = {{"-1", L"Original"}, {"0", L"0%"}, {"5", L"5%"}, {"10", L"10%"}, {"15", L"15%"},
    {"20", L"20%"}, {"25", L"25%"}, {"30", L"30%"}, {"35", L"35%"}, {"40", L"40%"}};
constexpr Choice lookCurves[] = {{"100", L"1.0 (linear)"}, {"125", L"1.25"}, {"150", L"1.5"}, {"175", L"1.75"}, {"200", L"2.0"}, {"250", L"2.5"}, {"300", L"3.0"}};
constexpr Choice lookSpeeds[] = {{"25", L"25%"}, {"40", L"40%"}, {"50", L"50%"}, {"60", L"60%"}, {"75", L"75%"}, {"85", L"85%"}, {"100", L"100%"}};
constexpr Choice percents[] = {{"0", L"Off"}, {"50", L"50%"}, {"75", L"75%"}, {"100", L"100%"}, {"125", L"125%"}, {"150", L"150%"}, {"200", L"200%"}};
constexpr Choice gyroSpeeds[] = {{"0", L"Off"}, {"1", L"1x"}, {"1.5", L"1.5x"}, {"2", L"2x"}, {"3", L"3x"}, {"4", L"4x"}, {"5", L"5x"}};
constexpr Choice padButtons[] = {
    {"0", L"Off"}, {"a", L"A"}, {"b", L"B"}, {"x", L"X"}, {"y", L"Y"}, {"lb", L"LB"}, {"rb", L"RB"},
    {"lt", L"LT"}, {"rt", L"RT"}, {"back", L"Back"}, {"start", L"Start"}, {"l3", L"L3"}, {"r3", L"R3"},
    {"up", L"Up"}, {"down", L"Down"}, {"left", L"Left"}, {"right", L"Right"}
};
constexpr Choice countdowns[] = {{"1", L"2 seconds"}, {"2", L"3 seconds"}, {"3", L"4 seconds"}};
constexpr Choice backups[] = {{"1", L"1"}, {"3", L"3"}, {"5", L"5"}, {"10", L"10"}, {"20", L"20"}};
constexpr Choice connections[] = {{"0", L"Ask as before"}, {"1", L"Offline at once"}};
constexpr Choice sharpHUD[] = {{"0", L"Original"}, {"1", L"Sharp"}};
constexpr Choice stays[] = {{"0", L"A few seconds"}, {"15", L"15 seconds"}, {"60", L"1 minute"}, {"300", L"5 minutes"}};
constexpr Choice pieces[] = {{"1000", L"1000"}, {"2000", L"2000"}, {"4000", L"4000"}, {"8000", L"8000"}};
constexpr Choice characterDetail[] = {{"0", L"Original"}, {"1", L"Extended"}, {"2", L"Maximum"}};
constexpr Choice reflections[] = {{"0", L"Original"}, {"1", L"Sharp"}, {"2", L"Full"}};
constexpr Choice glass[] = {{"0", L"Original"}, {"1", L"Sharp"}, {"2", L"Mirror"}, {"3", L"All buildings"}};
constexpr Choice models[] = {{"0", L"Original"}, {"1", L"Best"}};
constexpr Choice scenery[] = {{"0", L"Original"}, {"1", L"Twice as far"}, {"2", L"No limit"}};
constexpr Choice views[] = {
    {"75", L"75"}, {"80", L"80"}, {"85", L"85"}, {"90", L"90 (original)"}, {"95", L"95"},
    {"100", L"100"}, {"105", L"105"}, {"110", L"110"}, {"115", L"115"}, {"120", L"120"}
};
constexpr Choice cutscenes[] = {{"0", L"Original"}, {"1", L"Same as game"}};
constexpr Choice brightness[] = {{"0", L"Auto"}, {"80", L"80 nits"}, {"120", L"120 nits"}, {"160", L"160 nits"}, {"200", L"200 nits"}, {"240", L"240 nits"}, {"300", L"300 nits"}, {"400", L"400 nits"}};
constexpr Choice peak[] = {{"0", L"Auto"}, {"400", L"400 nits"}, {"600", L"600 nits"}, {"800", L"800 nits"}, {"1000", L"1000 nits"}, {"1200", L"1200 nits"}, {"1600", L"1600 nits"}, {"2000", L"2000 nits"}};
constexpr Choice hdr[] = {{"auto", L"Auto"}, {"off", L"Off"},
                          {"auto-black", L"Auto + true black"}, {"off-black", L"Off + true black"}};
constexpr Choice priority[] = {{"0", L"Normal"}, {"1", L"High"}, {"2", L"Highest"}};
constexpr Choice avoid[] = {{"0", L"Off"}, {"1", L"Prefer idle"}, {"2", L"Idle only"}};
constexpr Choice cores[] = {{"0", L"Auto"}, {"1", L"1"}, {"2", L"2"}, {"4", L"4"}, {"6", L"6"}, {"8", L"8"}, {"12", L"12"}, {"16", L"16"}, {"24", L"24"}, {"32", L"32"}};
constexpr Choice position[] = {{"right", L"Right"}, {"center", L"Center"}};
constexpr Choice heading[] = {{"", L"None"}, {"Unbound", L"Unbound"}, {"Performance", L"Performance"}};
constexpr Choice keyboards[] = {{"31E3", L"Wooting"}, {"", L"None"}};
constexpr Choice bias[] = {{"0", L"Original"}, {"-0.25", L"-0.25"}, {"-0.5", L"-0.5"}, {"-0.75", L"-0.75"}, {"-1", L"-1"}, {"-1.5", L"-1.5"}, {"-2", L"-2"}};
constexpr Choice fade[] = {{"0", L"Instant"}, {"1", L"1 second"}, {"3", L"3 seconds"}, {"5", L"5 seconds"}, {"10", L"10 seconds"}};
constexpr Choice lifetime[] = {{"1", L"Original"}, {"2", L"2x"}, {"4", L"4x"}, {"8", L"8x"}};
constexpr Choice shine[] = {{"0", L"Original"}, {"10", L"10 degrees"}, {"20", L"20 degrees"}, {"40", L"40 degrees"}, {"60", L"60 degrees"}, {"90", L"90 degrees"}};

// Arrow sliders. Values in hundredths keep the text exact, even after many steps.
// Static storage also lets the preview and the INI writer borrow the same string.
enum class Format { Decimal, FractionAsPercent, Percent, Multiplier };
template<int End, int Step, Format Form = Format::Decimal, int Start = 0>
struct Range {
    static_assert(Step > 0 && Start >= 0 && Start <= End && (End - Start) % Step == 0 && End <= 999);
    static constexpr int n = (End - Start) / Step + 1;
    char text[n][8]{};
    wchar_t label[n][8]{};
    Choice items[n]{};
    constexpr Range() {
        for (int i = 0; i < n; ++i) {
            int v = Start + i * Step;
            char* s = text[i];
            if constexpr (Form != Format::Percent) {
                *s++ = char('0' + v / 100);
                if (v % 100 || Form == Format::Multiplier || (v && Form == Format::FractionAsPercent)) {
                    *s++ = '.';
                    *s++ = char('0' + v / 10 % 10);
                    if (v % 10 || Form == Format::Multiplier) *s = char('0' + v % 10);
                }
            }
            if constexpr (Form == Format::Percent || Form == Format::FractionAsPercent) {
                wchar_t* w = label[i];
                if (v >= 100) *w++ = wchar_t('0' + v / 100);
                if (v >= 10) *w++ = wchar_t('0' + v / 10 % 10);
                *w++ = wchar_t('0' + v % 10);
                *w = '%';
                if constexpr (Form == Format::Percent)
                    for (auto c = label[i]; c != w; ++c) *s++ = char(*c);
            } else for (int j = 0; text[i][j]; ++j) label[i][j] = text[i][j];
            items[i] = {text[i], label[i]};
        }
    }
};
constexpr Range<200, 10, Format::Percent> bloom;
constexpr Range<100, 25, Format::Percent> motion;
constexpr Range<200, 25, Format::Percent, 100> supersamplingSizes;
constexpr Range<200, 25, Format::Percent, 75> subtitleSizes;
constexpr Choice photoKeys[] = {
    {"0", L"Unassigned"}, {"F1", L"F1"}, {"F2", L"F2"}, {"F3", L"F3"}, {"F4", L"F4"}, {"F11", L"F11"}
};
constexpr Range<400, 5, Format::Multiplier, 5> mouseSpeeds;
constexpr Range<200, 10, Format::FractionAsPercent> lightStrength;
constexpr Range<100, 5, Format::FractionAsPercent> shadeStrength;
constexpr Range<300, 25> softness;

enum Tab { Performance, Graphics, World, Camera, Glass, Input, Controller, Interface, Audio, Practice, Speedrun, System, Engine };
constexpr Choice sections[] = {
    {"0", L"Presets and frame rate"}, {"1", L"Graphics"}, {"2", L"World"}, {"3", L"Camera"},
    {"4", L"Glass and debris"}, {"5", L"Input"}, {"6", L"Controller"}, {"7", L"Interface"}, {"8", L"Sound"},
    {"9", L"Practice"}, {"10", L"Speedrun"}, {"11", L"Advanced: system"}, {"12", L"Advanced: engine"}
};
constexpr int tabCount = int(std::size(sections));
enum PageId { Video, Unbound, pageCount };
enum Mode { Live, Restart, Monitor, Prompts };
struct Setting {
    PageId scope; // Video includes the row in both preset transactions. All rows are shown on UNBOUND.
    Tab tab;
    const char *section, *key;
    const wchar_t* title;
    const char* fallback;
    const Choice* choices;
    int count;
    const wchar_t* help;
    Mode mode;
    const char* module;

    template<size_t N>
    constexpr Setting(PageId first, const char* s, const char* k, const wchar_t* t, const char* def, const Choice (&c)[N], const wchar_t* h, Mode m, Tab group, const char* owner)
        : scope(first), tab(group), section(s), key(k), title(t), fallback(def), choices(c), count((int)N), help(h), mode(m), module(owner) {}
};
constexpr Setting settings[] = {
    {Unbound, "Rate", "Limit", L"Frame rate limit", "0", limits, L"Frames per second. The game runs at the right speed at any rate.", Monitor, Performance, "Rate"},
    {Unbound, "Graphics", "KeepFps", L"Minimum frame rate", "0", targets, L"Draws a smaller scene to help reach this rate. Inactive with FSR.", Restart, Performance, "SceneScale"},
    {Unbound, "Graphics", "SmallestScene", L"Smallest scene", "67", sizes, L"How small the scene can get. Text and menus stay full size.", Restart, Performance, "SceneScale"},
    {Unbound, "Graphics", "SceneScale", L"Scene size", "100", sizes, L"FSR uses native AA at 100% and upscales below it. A smaller scene overrides Minimum frame rate and Supersampling.", Restart, Performance, "SceneScale"},
    {Unbound, "Graphics", "Supersampling", L"Supersampling", "100", supersamplingSizes.items, L"Draw the world at higher resolution. Inactive with FSR.", Restart, Performance, "Supersampling"},
    {Unbound, "Render", "Backend", L"Renderer", "dxvk", backends, L"Vulkan is usually faster.", Restart, Performance, "Renderer"},
    {Unbound, "Render", "AntiLag", L"AMD Anti-Lag 2", "1", toggle, L"Shorter input delay when the graphics card is the limit. Radeon and Vulkan only.", Live, Performance, "Renderer"},
    {Unbound, "Render", "Borderless", L"Borderless", "1", toggle, L"Keep Vulkan full screen open when you switch to another window.", Restart, Performance, "Renderer"},

    {Video, "Graphics", "EdgeSmoothing", L"Smoothing method", "1", smoothingMethods, L"SMAA smooths edges. FSR uses Scene size and disables Anti-Aliasing (MSAA), Supersampling and Minimum frame rate.", Restart, Graphics, "EdgeSmoothing"},
    {Video, "Graphics", "HighPrecision", L"High precision", "1", toggle, L"Draw with finer color steps to reduce bands in the sky and on walls.", Restart, Graphics, "Precision"},
    {Unbound, "Graphics", "Dither", L"Dithering", "1", toggle, L"Add fine noise to hide color bands.", Restart, Graphics, "Precision"},
    {Unbound, "Graphics", "HDR", L"HDR", "auto", hdr, L"Auto follows Windows HDR. True black removes the faint glow in black areas in SDR and HDR.", Restart, Graphics, "HDR"},
    {Unbound, "Graphics", "PaperWhite", L"Paper white", "0", brightness, L"Set how bright white text and menus look in HDR. Auto follows Windows.", Restart, Graphics, "HDR"},
    {Unbound, "Graphics", "Peak", L"Peak brightness", "0", peak, L"Set the brightest highlights in HDR. Auto follows the display.", Restart, Graphics, "HDR"},
    {Video, "Graphics", "ShadowQuality", L"Fine shadows", "1", toggle, L"Use larger shadow maps and soften the edges.", Restart, Graphics, "Quality"},
    {Video, "Graphics", "CharacterDetail", L"Character detail", "1", characterDetail, L"Keeps the finest character models 2.5 times further away, or at any distance.", Live, Graphics, "CharacterDetail"},
    {Video, "Graphics", "CharacterModels", L"Character models", "1", models, L"Use finer textures for Faith, Celeste and Pursuit.", Live, Graphics, "CharacterModels"},
    {Video, "Graphics", "CharacterShadows", L"Character shadow", "0", toggle, L"In sunlight people cast a dark shadow. Indoors it stays as it was.", Live, Graphics, "CharacterShadows"},
    {Video, "Graphics", "CharacterLight", L"Character lighting", "1", toggle, L"Soft light from the surroundings brings out faces and dark uniforms.", Live, Graphics, "CharacterLight"},
    {Unbound, "Graphics", "CharacterLightStrength", L"Light strength", "1.0", lightStrength.items, L"Set the strength of reflected light on characters.", Restart, Graphics, "CharacterLight"},
    {Unbound, "Graphics", "MipBias", L"Texture bias", "0", bias, L"Lower values sharpen distant textures but can cause flicker in motion.", Restart, Graphics, "Quality"},

    {Video, "Graphics", "SceneryDistance", L"Scenery distance", "0", scenery, L"Show distant objects sooner. Drawing more of the city can lower the frame rate.", Live, World, "SceneryDistance"},
    {Video, "Graphics", "AmbientOcclusion", L"Corner shading", "1", toggle, L"Shades corners. Direct3D 9 with Anti-Aliasing needs a Radeon.", Live, World, "AmbientOcclusion"},
    {Unbound, "Graphics", "AmbientOcclusionStrength", L"Shade strength", "0.35", shadeStrength.items, L"Set how dark the corners look with corner shading on.", Restart, World, "AmbientOcclusion"},
    {Video, "Graphics", "ContactShadows", L"Contact shadows", "1", toggle, L"Add small sun shadows where objects meet. Requires corner shading.", Restart, World, "AmbientOcclusion"},
    {Video, "Graphics", "Reflections", L"Reflections", "1", reflections, L"Set the detail of live mirrors on glass and screens. Full uses the whole screen.", Live, World, "Reflections"},
    {Video, "Graphics", "GlassReflections", L"Window glass", "1", glass, L"Sharp uses a still image. Mirror updates as you move and can lower the frame rate.", Live, World, "GlassReflections"},
    {Video, "Graphics", "FloorReflections", L"Floor reflections", "0", toggle, L"Reflect nearby objects on shiny floors while they are on screen.", Live, World, "FloorReflections"},

    {Unbound, "Graphics", "FieldOfView", L"Field of view", "90", views, L"How much you see to the sides in a level. Mouse speed and the scope stay as they are.", Live, Camera, "FieldOfView"},
    {Unbound, "Graphics", "CutsceneView", L"Cutscene view", "0", cutscenes, L"The view in scenes seen through Faith's eyes. Filmed scenes keep their own.", Live, Camera, "FieldOfView"},
    {Unbound, "Graphics", "FillScreen", L"Fill the screen", "0", toggle, L"No black bars beside or above the picture. Filmed scenes keep them.", Live, Camera, "FieldOfView"},
    {Unbound, "Graphics", "MotionBlur", L"Motion blur", "1", toggle, L"The blur at the edges of the picture when you run or fall fast.", Live, Camera, "PictureEffects"},
    {Unbound, "Graphics", "DepthOfField", L"Depth of field", "1", toggle, L"Blurs what is far behind something you look at up close. Bloom stays.", Live, Camera, "PictureEffects"},
    {Unbound, "Graphics", "Bloom", L"Bloom", "100", bloom.items, L"Set the glow around bright areas. 100% is original.", Live, Camera, "Bloom"},
    {Unbound, "Graphics", "SpeedLines", L"Speed lines", "1", toggle, L"The thin streaks that rush past while you sprint.", Live, Camera, "PictureEffects"},
    {Unbound, "Rate", "CameraMotion", L"Camera motion", "100", motion.items, L"Reduce bob, tilt and shake. Rolls, uncontrolled falls and Original 62 keep full motion.", Live, Camera, "CameraMotion"},
    {Unbound, "Photo", "Key", L"Photo mode", "F11", photoKeys, L"Freeze offline story play and fly the camera. Choose an unused key. Off in Original 62 and timed runs.", Live, Camera, "Photo"},
    {Video, "Graphics", "SmoothArms", L"Smooth arms", "1", toggle, L"Rounds the outline of your fingers, glove and arms.", Live, Camera, "SmoothArms"},
    {Video, "Rate", "SmoothAnimation", L"Smooth animation", "1", toggle, L"Smooths camera and joint motion between animation keys.", Live, Camera, "SmoothAnimation"},

    {Video, "Physics", "DebrisLies", L"Broken glass stays", "60", stays, L"How long newly resting pieces stay on the floor. Wind litter is untouched.", Live, Glass, "Debris"},
    {Video, "Physics", "DebrisMax", L"Pieces on the floor", "4000", pieces, L"Limit broken pieces, lying or flying. Wind litter does not count.", Live, Glass, "Debris"},
    {Unbound, "Physics", "DebrisFade", L"Fade time", "3", fade, L"How long resting pieces take to shrink away.", Restart, Glass, "Debris"},
    {Unbound, "Physics", "DebrisLifetime", L"Flying time", "4", lifetime, L"How long pieces can fly and slide compared to the original game.", Restart, Glass, "Debris"},
    {Unbound, "Graphics", "GlassSoftness", L"Glass filtering", "1.5", softness.items, L"Soften the crackle on broken glass to reduce sparkle in motion.", Restart, Glass, "Quality"},
    {Unbound, "Graphics", "GlassShineSoftness", L"Glass shine", "40", shine, L"Set how gradually a shard stops shining as it turns.", Restart, Glass, "GlassShine"},
    {Video, "Physics", "EffectsRate", L"Effects physics", "62", effects, L"How often glass, cloth and smoke are computed. More steps cost frame rate.", Live, Glass, "EffectsPhysics"},
    {Unbound, "Physics", "SmoothDebris", L"Smooth debris", "1", toggle, L"Show small pieces in motion between effects steps.", Restart, Glass, "Debris"},
    {Unbound, "Physics", "SmoothChunks", L"Smooth chunks", "1", toggle, L"Show large pieces and loose crates moving between physics steps.", Restart, Glass, "EffectsPhysics"},

    {Unbound, "Input", "ButtonPrompts", L"Button prompts", "follow", prompts, L"Follow the last device. Choose PlayStation if Steam reports an Xbox pad.", Prompts, Input, "Input"},
    {Unbound, "Input", "RawMouse", L"Raw mouse", "1", toggle, L"Reads every mouse movement directly.", Restart, Input, "Mouse"},
    {Unbound, "Input", "MouseSmoothing", L"Mouse smoothing", "auto", mouseSmoothing, L"Automatic uses the game setting at 62 Hz and is off otherwise.", Live, Input, "MouseTurn"},
    {Unbound, "Input", "EvenMouse", L"Even mouse speed", "0", toggle, L"Turn equally fast in all directions, even at steep angles. Off in Original 62.", Live, Input, "MouseSpeed"},
    {Unbound, "Input", "MouseSpeed", L"Mouse speed", "1.00", mouseSpeeds.items, L"Multiply mouse sensitivity. Original 62 uses 1.00.", Live, Input, "MouseSpeed"},
    {Unbound, "Rate", "LateInput", L"Late input", "0", toggle, L"Reads input as late as possible. Shorter delay for about 5% fewer frames.", Live, Input, "Rate"},
    {Unbound, "Input", "AnalogKeyboards", L"Analog keyboard", "31E3", keyboards, L"Treat this keyboard's controller as a keyboard. More IDs go in unbound.ini.", Restart, Input, "XInput"},

    {Unbound, "Input", "ControllerFeel", L"Controller feel", "2", controllerFeel, L"Full adds movement, impacts and trigger effects. Rumble only keeps game vibration. Off keeps direct controls.", Live, Controller, "Controller"},
    {Unbound, "Input", "Touchpad", L"Touchpad", "1", toggle, L"Click and hold the left half for the last checkpoint. Click the right half for Reaction Time.", Live, Controller, "Controller"},
    {Unbound, "Input", "TouchLook", L"Touchpad look", "100", percents, L"Swipe to look around. At 100% a full width turns you 180 degrees. Clicks work separately.", Live, Controller, "Controller"},
    {Unbound, "Input", "GyroLook", L"Gyro look", "0", gyroSpeeds, L"Turn the controller to look around. At 1x the camera turns as far as the controller.", Live, Controller, "Controller"},
    {Unbound, "Input", "ButtonL4", L"L4", "x", padButtons, L"Choose a button for the left paddle. X activates Reaction Time.", Live, Controller, "Controller"},
    {Unbound, "Input", "ButtonR4", L"R4", "y", padButtons, L"Choose a button for the right paddle. Y picks up or drops a weapon.", Live, Controller, "Controller"},
    {Unbound, "Input", "ButtonL5", L"L5", "b", padButtons, L"Choose a button for L5 (left Fn on DualSense Edge). B looks at the objective.", Live, Controller, "Controller"},
    {Unbound, "Input", "ButtonR5", L"R5", "a", padButtons, L"Choose a button for R5 (right Fn on DualSense Edge). A uses an object.", Live, Controller, "Controller"},
    {Unbound, "Input", "ControllerSpeaker", L"Radio on controller", "1", radioModes, L"Both adds radio voices to the DualSense speaker. Controller only mutes them in the main sound while the pad plays them.", Live, Controller, "Controller"},
    {Unbound, "Input", "ControllerVolume", L"Radio volume", "100", radioVolumes, L"How loud radio voices are on the DualSense. Nothing clips at any setting.", Live, Controller, "Controller"},
    {Unbound, "Input", "StickDeadZone", L"Stick dead zone", "-1", stickDeadZones, L"Ignore small movements near the centre of both sticks. Original keeps the game's dead zone.", Live, Controller, "XInput"},
    {Unbound, "Input", "LookCurve", L"Look curve", "100", lookCurves, L"Higher values slow small turns on the right stick. Full tilt stays the same.", Live, Controller, "XInput"},
    {Unbound, "Input", "LookSpeed", L"Look speed", "100", lookSpeeds, L"Set how fast the right stick turns the camera.", Live, Controller, "XInput"},
    {Unbound, "Input", "InvertStick", L"Invert right stick", "0", toggle, L"Reverse up and down on the right stick. Mouse movement stays the same.", Live, Controller, "XInput"},

    {Unbound, "UI", "ScaleHUD", L"Scale interface", "1", toggle, L"Keep the shape and size of menus and the HUD on wide displays.", Restart, Interface, "HUDScale"},
    {Unbound, "UI", "SharpHUD", L"Sharp HUD", "0", sharpHUD, L"Sharpen sights, icons and menu text. May lower the frame rate.", Live, Interface, "SharpHUD"},
    {Unbound, "UI", "SubtitleSize", L"Subtitle size", "100", subtitleSizes.items, L"Change subtitle size and wrap long lines to fit the screen.", Live, Interface, "HUDScale"},
    {Unbound, "UI", "SubtitleBox", L"Subtitle box", "0", toggle, L"Put a dark, transparent background behind subtitles.", Live, Interface, "HUDScale"},
    {Unbound, "UI", "CentreDot", L"Centre dot", "100", percents, L"Resize or hide the dot in the middle of the screen.", Live, Interface, "HUDScale"},
    {Unbound, "Overlay", "FrameRate", L"Frame counter", "0", toggle, L"Shows frames per second, with the slowest 1% below.", Live, Interface, "FrameRateCounter"},
    {Unbound, "Overlay", "Detail", L"Detailed counter", "0", toggle, L"Add a graph, frame times, game steps and debris to the counter.", Restart, Interface, "FrameRateCounter"},
    {Unbound, "Overlay", "Position", L"Counter position", "right", position, L"Place the counter on the right or in the middle of the top edge.", Restart, Interface, "FrameRateCounter"},
    {Unbound, "Overlay", "Title", L"Counter title", "", heading, L"Choose a heading for the detailed counter. Set your own in unbound.ini.", Restart, Interface, "FrameRateCounter"},
    {Unbound, "Startup", "SkipIntro", L"Skip intro videos", "1", toggle, L"Goes straight to the menu.", Restart, Interface, "Startup"},
    {Unbound, "Saves", "Backup", L"Back up saves", "1", toggle, L"Keep verified copies of changed saves and warn if Windows blocks saving.", Restart, Interface, "Saves"},
    {Unbound, "Saves", "Keep", L"Backups per save", "10", backups, L"How many verified copies to keep for each save or profile.", Restart, Interface, "Saves"},
    {Unbound, "Startup", "OfflineTrials", L"Race connection", "0", connections, L"Skip the connection question for offline time trials and speed runs.", Restart, Interface, "OfflineTrials"},

    {Unbound, "Practice", "Enabled", L"Practice tools", "0", toggle, L"Every frame only. Save spots and slow motion work only in offline story play.", Live, Practice, "Practice"},
    {Unbound, "Practice", "Speedometer", L"Speedometer", "0", toggle, L"Show speed, peak and current move. Requires Practice tools. Check leaderboard rules.", Live, Practice, "Practice"},
    {Unbound, "Practice", "Keys", L"Pressed keys", "0", toggle, L"Show movement, actions and time between presses. Requires Practice tools. Check leaderboard rules.", Live, Practice, "Practice"},
    {Unbound, "Practice", "Timing", L"Move timing", "0", toggle, L"Estimate how early or late a trick input was. Requires Practice tools. Check leaderboard rules.", Live, Practice, "Practice"},

    {Unbound, "Rate", "EngineRate", L"Game engine", "0", engineRates, L"Original timing for speedruns. Movement keys respond later. Free look stays quick.", Live, Speedrun, "Engine62"},
    {Unbound, "Rate", "ExactClock", L"Exact chapter clock", "1", toggle, L"Correct rounding of chapter race time and distance. Off in Original 62.", Live, Speedrun, "ExactClock"},
    {Unbound, "Rate", "StockWindows", L"Trick timing", "1", toggle, L"Match the original timing of wall boosts and other moves at high rates.", Restart, Speedrun, "StockWindows"},
    {Unbound, "Splits", "Panel", L"Splits", "0", toggle, L"Show or hide checkpoint times against your best, even during a run.", Live, Speedrun, "Splits"},
    {Unbound, "Splits", "LiveSplit", L"LiveSplit", "0", toggle, L"Send times to the local LiveSplit pipe from the next start. Saves runs even with Splits off.", Live, Speedrun, "Splits"},
    {Unbound, "Startup", "Countdown", L"Trial countdown", "3", countdowns, L"Time before the next offline trial starts. Original 62 keeps four seconds.", Live, Speedrun, "Countdown"},
    {Unbound, "Startup", "UnlockTrials", L"Open all races", "0", toggle, L"Choose any time trial or speedrun offline. Profile unlocks stay unchanged.", Restart, Speedrun, "UnlockTrials"},
    {Unbound, "Core", "QuickRestart", L"Quick restart", "1", toggle, L"After a death, wait only as long as textures are still loading.", Restart, Speedrun, "QuickRestart"},

    {Unbound, "Render", "FreeStuckPace", L"Recover pacing", "1", toggle, L"Recover the frame rate if it drops after switching windows.", Restart, System, "Pace"},
    {Unbound, "Smooth", "FrameThreadPriority", L"Frame priority", "2", priority, L"Give drawing higher priority while playing on six or more cores.", Restart, System, "Smooth"},
    {Unbound, "Smooth", "AvoidInterruptedCore", L"Busy cores", "1", avoid, L"Keep drawing away from cores busy with devices such as your mouse.", Restart, System, "Smooth"},
    {Unbound, "Physics", "EffectsCores", L"Effects threads", "0", cores, L"Set how many threads test glass and particles against the level.", Restart, System, "EffectsCores"},
    {Unbound, "Physics", "ReserveFrameCores", L"Reserve cores", "1", toggle, L"With automatic effects threads, leave more cores free for drawing.", Restart, System, "EffectsCores"},
    {Unbound, "Core", "FastHeap", L"Fast memory", "1", toggle, L"Give each thread its own memory pool to reduce waiting.", Restart, System, "Heap"},
    {Unbound, "Render", "CheckDeviceOncePerFrame", L"Device checks", "1", toggle, L"Check the graphics device once per frame instead of for each object.", Restart, System, "RenderWaits"},
    {Unbound, "Render", "NeverWaitForOverlay", L"Skip overlay wait", "1", toggle, L"Avoid waiting for the Steam overlay when it is closed.", Restart, System, "OverlayWait"},
    {Unbound, "SpareTime", "HeldKeysOnly", L"Held keys", "1", toggle, L"Ask Windows only about keys you are holding.", Restart, System, "SpareTime"},
    {Unbound, "FastLoad", "ControllerQuery", L"Find controllers", "1", toggle, L"Find controllers by name to start the game sooner.", Restart, System, "FastLoad"},
    {Unbound, "FastLoad", "ReadAhead", L"Read ahead", "1", toggle, L"Read larger blocks of data during startup.", Restart, System, "FastLoad"},
    {Unbound, "FastLoad", "ShaderCRC", L"Shader checks", "1", toggle, L"Check shaders faster when loading the game.", Restart, System, "FastLoad"},
    {Unbound, "SpareTime", "SoundRate", L"Sound updates", "0", toggle, L"Update sound 62 times a second. New sounds still start immediately.", Restart, System, "SpareTime"},

    {Unbound, "FastTick", "MatrixMath", L"Fast math", "1", toggle, L"Speed up matrix calculations. Rounding can differ from the original.", Restart, Engine, "FastTick"},
    {Unbound, "FastTick", "ScriptVM", L"Fast scripts", "1", toggle, L"Reduce the work needed to run each game script.", Restart, Engine, "FastTick"},
    {Unbound, "Render", "FastVisibility", L"Fast visibility", "1", toggle, L"Check which objects are in view in batches.", Restart, Engine, "FastVisibility"},
    {Unbound, "Render", "NeverWaitForVisibility", L"Reuse visibility", "1", toggle, L"Reuse a late result for one frame. If the next is late too, draw the object.", Restart, Engine, "RenderWaits"},
    {Unbound, "Render", "FastSmallPictures", L"Light captures", "1", toggle, L"Skip objects outside the small views used for character lighting.", Restart, Engine, "FastSmallPictures"},
    {Unbound, "FastTick", "TextureStreamingRate", L"Texture updates", "1", toggle, L"Choose textures to load 62 times a second, even at higher rates.", Restart, Engine, "FastTick"},
    {Unbound, "FastTick", "OffscreenSkelRate", L"Hidden poses", "1", toggle, L"Update characters outside your view 62 times a second.", Restart, Engine, "FastTick"},
    {Unbound, "Physics", "EffectsOffGameThread", L"Parallel effects", "1", toggle, L"Compute glass, cloth and particles alongside the game.", Restart, Engine, "EffectsPhysics"},
    {Unbound, "Physics", "ClothOffGameThread", L"Parallel cloth", "1", toggle, L"Run curtain and tarp physics alongside the game on any graphics card.", Restart, Engine, "ClothPhysics"},
    {Unbound, "Render", "FastCloth", L"Fast cloth", "1", toggle, L"Move four points of a curtain or flag at a time.", Restart, Engine, "FastCloth"},
    {Unbound, "Sound", "Spatial", L"3D sound", "1", soundModes, L"Follow Windows spatial sound, headphones or speakers. Original uses the game's audio driver.", Restart, Audio, "Sound"},
    {Unbound, "Physics", "OwnPhysX", L"Bundled PhysX", "1", toggle, L"Use the physics library supplied with the game.", Restart, Engine, "EffectsCores"},
};
constexpr int count = (int)std::size(settings);
int Cycle(int pos, int n, int step) { return (pos + n + step) % n; }

// These choices exist only in the arrow handlers and display string.
// The stock button, its data store and the profile always use indices 0..4.
enum Preset { Custom, Frames, Ultra };
constexpr bool preferNativeUltra = false;  // Only on machines that can offer FSR 3.1.
constexpr int highest = 4;
constexpr Choice presets[] = {{"", L"Custom"}, {"frames", L"UNBOUND FRAMES"}, {"ultra", L"UNBOUND ULTRA"}};
struct Pair { const char *key, *frames, *ultra; };
constexpr Pair values[] = {
    {"AntiAliasing",      "0", "4"},
    {"EdgeSmoothing",     "0", "1"},
    {"AmbientOcclusion",  "0", "1"},
    {"ContactShadows",    "0", "1"},
    {"ShadowQuality",     "0", "1"},
    {"CharacterDetail",   "2", "2"},
    {"CharacterLight",    "0", "1"},
    {"SmoothArms",        "1", "1"},
    {"CharacterModels",   "1", "1"},
    {"CharacterShadows",  "0", "1"},
    {"SceneryDistance",   "0", "1"},
    {"Reflections",       "0", "2"},
    {"GlassReflections",  "0", "3"},
    {"FloorReflections",  "0", "1"},
    {"HighPrecision",     "1", "1"},
    {"DebrisMax",      "1000", "8000"},
    {"DebrisLies",        "0", "300"},
    {"EffectsRate",      "62", "0"},
    {"SmoothAnimation",   "1", "1"},
};
const char* Value(const char* key, Preset preset, bool nativeUltra = false) {
    if (preset == Ultra && nativeUltra) {
        if (!strcmp(key,"AntiAliasing")) return "0";
        if (!strcmp(key,"EdgeSmoothing")) return "3";
        if (!strcmp(key,"SceneScale")) return "100";
    }
    for (const auto& v : values) if (!strcmp(key, v.key)) return preset == Frames ? v.frames : v.ultra;
    return nullptr;
}
int Samples(Preset preset, int four, int current, bool nativeUltra = false) {
    if (*Value("AntiAliasing",preset,nativeUltra) == '0') return 0;
    return four > 0 ? four : current;
}
bool OffersCity(bool listener, unsigned version) {
    return listener && version == UbCityVersion;
}

struct StockValues {
    int texture, quality, aa, physx;
    bool operator==(const StockValues&) const = default;
};
// Only the four existing controls move. If the game refuses a change,
// restore them before considering another choice or previewing our rows.
template<class Read, class Write>
bool TryStockPreset(int aa, Read read, Write write) {
    StockValues before = read(), wanted{highest, highest, aa, 1};
    write(wanted);
    if (read() == wanted) return true;
    write(before);
    return false;
}

// Navigation and preset controls have no listener or per-row INI value.
constexpr int selector = -1, presetRow = -2, mapRow = -3;
constexpr Setting sectionRow{Unbound, "", "Group", L"Group", "", sections,
    L"Use left or right to switch groups. Save Settings saves changes in all groups.", Live, Performance, "Menu"};
constexpr Setting presetSpec{Unbound, "", "Preset", L"Preset", "", presets,
    L"Presets set Anti-Aliasing, texture quality, graphics quality and PhysX. They override individual Unbound graphics settings.", Live, Performance, "Menu"};
constexpr Setting mapSpec{Unbound, "", "CustomMap", L"Custom map", "", sections,
    L"Choose a map with the arrows. Press Enter or A to play offline.", Live, Interface, "Menu"};

// StartGame concatenates the package name into a travel command. Never pass
// directories, URL options, whitespace, command separators or UI markup.
std::wstring CustomMap(const wchar_t* path) {
    auto name = path;
    for (auto p = path; *p; ++p) if (*p == L'\\' || *p == L'/') name = p + 1;
    auto ext = wcsrchr(name,L'.');
    if (!ext || _wcsicmp(ext,L".me1") || ext == name || ext - name > 63 || *name == L'-') return {};
    for (auto p = name; p < ext; ++p)
        if (!(*p >= L'a' && *p <= L'z') && !(*p >= L'A' && *p <= L'Z') &&
            !(*p >= L'0' && *p <= L'9') && *p != L'_' && *p != L'-') return {};
    std::wstring map(name,ext);
    if (!_wcsicmp(map.c_str(),L"Entry") || !_wcsicmp(map.c_str(),L"Restart")) return {};
    // All shipped levels, including their streamed pieces and trials.
    for (auto root : {L"TdMainMenu",L"Tutorial",L"Edge",L"Escape",L"Stormdrain",L"Cranes",
                      L"Subway",L"Mall",L"Factory",L"Boat",L"Convoy",L"Scraper"}) {
        size_t n = wcslen(root);
        if (!_wcsnicmp(name,root,n) && (name[n] == L'_' || name[n] == L'.')) return {};
        if (!_wcsnicmp(name,L"TT_",3) && !_wcsnicmp(name+3,root,n) &&
            map.size() == n+8 && !_wcsicmp(name+n+6,L"_p.me1")) return {};
    }
    return map;
}

struct MapList {
    std::vector<std::wstring> names;
    int selected = 0;
    void Sort() {
        auto cmp = [](const auto& a, const auto& b) { return _wcsicmp(a.c_str(),b.c_str()); };
        std::sort(names.begin(),names.end(),[&](auto& a, auto& b){ return cmp(a,b) < 0; });
        names.erase(std::unique(names.begin(),names.end(),[&](auto& a, auto& b){ return !cmp(a,b); }),names.end());
        selected = 0;
    }
    void Step(int step) { selected = Cycle(selected,int(names.size())+1,step); }
    const wchar_t* Current() const { return selected ? names[selected-1].c_str() : L"Choose"; }
};
struct VisibleRows {
    int items[count + 2]{}, num = 0;
    void Add(int item) {
        if (!num) items[num++] = selector;
        items[num++] = item;
    }
};

struct Tabs {
    VisibleRows list[tabCount];
    bool available[count]{};
    int first = -1, largest = -1, num = 0;
    template<class F> void Build(bool offerPreset, F present, bool maps = false) {
        *this = {};
        if (offerPreset) list[Performance].Add(presetRow);
        for (int i = 0; i < count; ++i) if (present(i)) {
            available[i] = true;
            list[settings[i].tab].Add(i);
        }
        if (maps) list[Interface].Add(mapRow);
        for (int t = 0; t < tabCount; ++t) if (list[t].num) {
            ++num;
            if (first < 0) first = t;
            if (largest < 0 || list[t].num > list[largest].num) largest = t;
        }
    }
    int Restore(int previous) const {
        return previous >= 0 && previous < tabCount && list[previous].num ? previous : first;
    }
    int Next(int from, int step) const {
        if (num <= 1) return from;
        do from = Cycle(from, tabCount, step); while (!list[from].num);
        return from;
    }
};

// Fractions of the stock SettingsPanel. Leave room below the selector and
// keep the mouse rectangles disjoint at the densest layout.
struct Span { float start, end; };
constexpr Span Placement(int row, int total) {
    float pitch = std::min(.098f,.965f / total);
    float start = .012f + row * pitch + (row ? .02f : 0);
    return {start, start + std::min(.068f,pitch * .94f)};
}

bool SonyAvailable() {
    auto hud = ub::Registered("SharpHUD");
    return hud && hud->on;
}

// Keep unknown INI values as an extra choice. Don't rewrite them on an unrelated Accept.
struct Edit {
    char initial[256], hz[16];
    wchar_t hzText[16];
    int saved, selected, standard, options;
    bool locked;
    unsigned char offered[3];

    Choice Option(const Setting& s, int i) const {
        return s.choices[s.choices == smoothingMethods && i >= 3 ? offered[i-3] : i];
    }
    int Size() const { return standard + (saved == standard); }
    bool Dirty() const { return !locked && saved != selected; }
    int Find(const Setting& s, const char* value) const {
        for (int i = 0; i < options; ++i)
            if (!_stricmp(Option(s,i).value, value)) return i;
        return options;
    }
    void Begin(const Setting& s, const char* value, int refresh, bool readOnly = false, bool city = false, bool sony = true, bool fsr = false, uint32_t mask = 0) {
        strcpy_s(initial, value);
        locked = readOnly;
        options = s.count - (s.choices == glass && !city) - (s.mode == Prompts && !sony);
        if (s.choices == smoothingMethods) {
            options = fsr ? 3 : 2;
            for (unsigned char i = 3; fsr && i < s.count; ++i)
                if (mask & (1u << (s.choices[i].value[0]-'0'))) offered[options++ - 3] = i;
        }
        standard = options;
        if (s.mode == Monitor && refresh > 1) {
            sprintf_s(hz, "%d", refresh);
            swprintf_s(hzText, L"%d", refresh);
            if (Find(s, hz) == s.count) ++standard;
        }
        const char* shown = initial;
        // Leave a transferred profile intact on disk. Show the actual fallback.
        if (s.choices == smoothingMethods && initial[0] >= '3' && initial[0] <= '6' &&
            !initial[1] && Find(s, initial) == options) shown = "1";
        if (s.choices == glass && !city && !strcmp(initial, "3")) shown = "2";
        if (s.mode == Prompts && !sony && !_stricmp(initial, "playstation")) shown = "controller";
        saved = Find(s, shown);
        if (saved == s.count && standard > s.count && strcmp(initial, hz)) ++saved;
        selected = saved;
    }
    // A probe can finish after the player has changed this row.
    void Offer(const Setting& s, uint32_t mask) {
        const bool edited = Dirty();
        const char* pending = Current(s).value;
        char original[sizeof initial];
        strcpy_s(original,initial);
        Begin(s,original,0,locked,false,true,true,mask);
        if (edited) selected = Find(s,pending);
    }
    Choice Current(const Setting& s) const {
        if (selected < options) return Option(s,selected);
        if (selected < standard) return {hz, hzText};
        if (s.mode == Prompts && !_stricmp(initial, "stock")) return {initial, L"Game default"};
        return {initial, L"Custom"};
    }
    void Step(int direction) { if (!locked) selected = Cycle(selected, Size(), direction); }
    void Reset(const Setting& s) { if (!locked) selected = Find(s, s.fallback); }
    void Cancel() { selected = saved; }
};

using Apply = void (*)(const char*);
Apply listeners[count];
Apply cityListener;
double (*mouseTurnCm)();
bool (*hasSpeaker)();
bool (*hasExtras)();

const wchar_t* MouseHelp(const Setting& s, wchar_t (&text)[160]) {
    double cm = mouseTurnCm ? mouseTurnCm() : 0;
    if (!(cm > 0 && cm < 1.e6)) return s.help;
    if (_snwprintf_s(text, _TRUNCATE, L"%s %.2f cm per full turn.", s.help, cm) < 0) return s.help;
    return text;
}

void ApplyValue(int i, const char* value) {
    // Custom values can come from the INI when we cancel or cycle back.
    // Numeric listeners use atof. Match the decimal separator in CfgFloat.
    const auto choices = settings[i].choices;
    char number[256];
    if ((choices == limits || choices == views || choices == stays || choices == effects ||
         choices == gyroSpeeds || choices == percents) && strchr(value, ',')) {
        strcpy_s(number, value);
        *strchr(number, ',') = '.';
        value = number;
    }
    if (listeners[i]) listeners[i](value);
    if (settings[i].choices == glass && cityListener) cityListener(value);
}

bool PageEnabled() { return ub::CfgBool("Menu","Page",true); }

bool Present(int i) {
    const auto& s = settings[i];
    auto owner = ub::Registered(s.module);
    if (!owner) return false;
    if (!strcmp(s.module,"XInput") && !ub::CfgBool("Modules","Input",true)) return false;
    if (s.choices == supersamplingSizes.items) {
        auto scale = ub::Registered("SceneScale");
        if (!scale || !scale->on) return false;
    }
    if (s.choices == backends && !ub::HasVulkanFile()) return false;
    if (!strcmp(s.key, "AntiLag")) {
        auto rate = ub::Registered("Rate");
        if (!rate || !rate->on) return false;
    }
    if ((!strcmp(s.key, "ControllerSpeaker") || !strcmp(s.key, "ControllerVolume")) && (!hasSpeaker || !hasSpeaker())) return false;
    if (s.choices == padButtons && (!hasExtras || !hasExtras())) return false;
    return s.mode == Restart ? ub::CfgBool("Modules",s.module,true) : owner->on && listeners[i] != nullptr;
}

// Both pages use the same transaction, filtered to linked values on Video.
struct Changes {
    Edit edits[count]{};
    bool used[count]{};
    Preset preset = Custom;
    bool nativeUltra = false;

    // Radio volume does nothing while Radio on controller shows Off. Its arrows stop, like a locked row.
    bool Idle(int i) const {
        if (strcmp(settings[i].key, "ControllerVolume")) return false;
        for (int j = 0; j < count; ++j)
            if (!strcmp(settings[j].key, "ControllerSpeaker"))
                return used[j] && !strcmp(edits[j].Current(settings[j]).value, "0");
        return false;
    }
    bool Frozen(int i) const { return edits[i].locked || Idle(i); }

    const char* Target(int i, Preset p) const {
        if (!used[i] || (settings[i].scope != Video && !(nativeUltra && !strcmp(settings[i].key,"SceneScale"))))
            return nullptr;
        const char* v = Value(settings[i].key, p, nativeUltra);
        if (v && settings[i].choices == glass && edits[i].options == 3 && !strcmp(v,"3")) return "2";
        return v;
    }
    bool Matches(Preset p) const {
        if (!ub::preset::Available()) return false;
        for (int i = 0; i < count; ++i) if (auto v = Target(i,p))
            if (strcmp(edits[i].Current(settings[i]).value, v)) return false;
        return true;
    }
    bool Allows(Preset p) const {
        if (!ub::preset::Available()) return false;
        for (int i = 0; i < count; ++i) {
            auto v = Target(i,p);
            if (!v) continue;
            auto& e = edits[i];
            int index = e.Find(settings[i],v);
            if (index == e.options || (e.locked && index != e.selected)) return false;
        }
        return true;
    }
    // Try each preset before touching the live settings. A locked or
    // unavailable choice is skipped in either direction, including at wrap.
    template<class TryStock> int NextQuality(int stock, int step, TryStock tryStock) const {
        int next = preset == Custom ? stock : highest + preset;
        for (;;) {
            next = Cycle(next, highest + (int)std::size(presets), step);
            if (next <= highest) return next;
            auto p = Preset(next - highest);
            if (Allows(p) && tryStock(p)) return next;
        }
    }
    template<class Preview> void Stage(Preset p, Preview preview) {
        if (!Allows(p)) return;
        for (int i = 0; i < count; ++i) {
            auto& e = edits[i];
            auto v = Target(i,p);
            if (!v || e.locked) continue;
            int index = e.Find(settings[i], v);
            if (index == e.options || index == e.selected) continue;
            e.selected = index;
            preview(i);
        }
        preset = p;
    }
    template<class TryStock> Preset NextPreset(int step, TryStock tryStock) const {
        int next = preset;
        for (int i = 0; i < 2; ++i) {
            next = Cycle(next, int(std::size(presets)), step);
            if (next == Custom || (Allows(Preset(next)) && tryStock(Preset(next)))) return Preset(next);
        }
        return preset;
    }
    template<class Match> void Finish(bool save, bool write, const char* path, bool quality, Match stockMatches) {
        using ub::Log;
        const bool update = write && quality && ub::preset::Available();
        for (int i = 0; i < count; ++i) if (used[i]) {
            auto& e = edits[i];
            if (!e.Dirty()) continue;
            auto& s = settings[i];
            const char* v = e.Current(s).value;
            if (write && ub::preset::Save(path, s.section, s.key, v)) {
                Log("Menu: saved %s.%s = %s", s.section, s.key, v);
                if (s.choices == glass && cityListener) {
                    ub::Shared().citySaved = !strcmp(v, "3");
                    if (ub::Shared().citySaved) cityListener(v);  // promote a one-map preview
                }
                e.saved = e.selected;
            } else {
                if (save) Log("Menu: write failed for %s.%s, error %lu", s.section, s.key, GetLastError());
                e.Cancel();
                ApplyValue(i,e.initial);
                Log("Menu: reverted %s.%s", s.section, s.key);
            }
        }
        if (update) {
            if (preset != Custom && (!Matches(preset) || !stockMatches(preset))) preset = Custom;
            const char* value = presets[preset].value;
            if (ub::preset::Save(path, "Menu", "Preset", value)) {
                Log("Menu: saved preset %s",value);
                if (preset != Custom && !ub::preset::Stamp(path)) Log("Menu: could not write preset version, error %lu",GetLastError());
            }
            else Log("Menu: could not write preset, error %lu",GetLastError());
        }
        if (!save) preset = Custom;
    }
    bool RestartPending() const {
        for (int i = 0; i < count; ++i)
            if (used[i] && settings[i].mode == Restart && edits[i].Dirty()) return true;
        return false;
    }
};
} // namespace

const char* ub::preset::Target(const char* key, bool ultra) {
    return Value(key, ultra ? Ultra : Frames);
}
bool ub::preset::Included(const char* key) {
    for (const auto& s : settings) if (!strcmp(key, s.key)) return Registered(s.module) != nullptr;
    return false;
}
bool ub::preset::Holds(bool ultra, const char* path) {
    if (!Available()) return false;
    for (auto& s : settings) {
        if (!Registered(s.module)) continue;
        const char* want = Target(s.key, ultra);
        if (!want || Changed(s.key)) continue;
        char value[64];
        Read(path, s.section, s.key, value);
        if (_stricmp(*value ? value : s.fallback, want)) return false;
    }
    return true;
}

#ifndef UB_MENU_TEST
namespace {
using ub::At;
using ub::Log;
// The renderer exposes IUbCity on its D3D9 device. Query only the
// version prefix, once per page open, and never retain the interface.
struct __declspec(uuid("9b1f2c64-6f0e-4d0a-9c1c-5a5bd1c17c17")) CityVersion : IUnknown {
    virtual uint32_t STDMETHODCALLTYPE GetVersion() = 0;
};
bool CityAvailable() {
    if (!cityListener) return false;
    auto device = ub::Global<IUnknown*>(0x2079CCC);
    CityVersion* city = nullptr;
    if (!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&city))) || !city) return false;
    unsigned version = city->GetVersion();
    city->Release();
    return OffersCity(true,version);
}

int MonitorHz() {
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    DEVMODEW mode{};
    mode.dmSize = sizeof mode;
    HWND window = GetActiveWindow();
    if (!window) {
        HWND foreground = GetForegroundWindow();
        DWORD pid{};
        GetWindowThreadProcessId(foreground, &pid);
        if (pid == GetCurrentProcessId()) window = foreground;
    }
    if (window && GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info) &&
        EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode)) return (int)mode.dmDisplayFrequency;
    Log("Menu: display query failed, using preset limits");
    return 0;
}

// UE3 1.0.1.0. ProcessEvent copies ParmsSize bytes and passes params + ReturnValueOffset to Func.
// No out parameters in these calls. String inputs are borrowed for the synchronous call.
struct String { const wchar_t* data; int num, max; };
struct Name { int index, number; };
struct Delegate { void* object; Name name; };
struct Children { void** data; int num, max; };
constexpr uintptr_t processEvent = 0x114AB80, objects = 0x204A344, names = 0x204E7D8, exiting = 0x2020780;
bool Callable(void* obj) { return obj && ub::VT(obj, 0xF4) == processEvent; }
struct Arg { const char* name; int& off; int size = 4; };
bool Fields(void* type, const char* path, std::initializer_list<Arg> list, int capacity = 0) {
    if (!type) { Log("Menu: missing %s", path); return false; }
    for (auto a : list) {
        a.off = ub::FieldOffset(type, a.name);
        if (a.off < 0 || (capacity && a.off > capacity - a.size)) {
            Log("Menu: bad field %s.%s (%d)", path, a.name, a.off);
            return false;
        }
    }
    return true;
}
struct Event {
    void* fn;
    int result;
    bool Load(const char* path, uintptr_t exec, std::initializer_list<Arg> args, bool returns = false) {
        fn = ub::FindObject("Function", path);
        if (!fn || At<uintptr_t>(fn, 0xAC) != exec || At<WORD>(fn, 0x94) ||
            !(At<unsigned>(fn, 0x90) & 0x402) || !At<void*>(fn, 0x54)) {
            Log("Menu: missing or incompatible function %s", path);
            return false;
        }
        int size = At<WORD>(fn, 0xA2);
        result = At<WORD>(fn, 0xA4);
        if (size > 64 || (!size && args.size()) ||
            (returns && (result > size - 4 || result != ub::FieldOffset(fn, "ReturnValue")))) {
            Log("Menu: bad signature %s size %d return %d", path, size, result);
            return false;
        }
        return Fields(fn, path, args, size);
    }
};
struct Params {
    alignas(8) unsigned char bytes[64]{};
    template<class T> void Put(int off, T v) { memcpy(bytes + off, &v, sizeof v); }
    void Call(void* self, const Event& ev) {
        using Process = void(__thiscall*)(void*, void*, void*, void*);
        ((Process)ub::VT(self, 0xF4))(self, ev.fn, bytes, nullptr);
    }
};

struct MapLauncher {
    void* (*offlineMenu)();
    void* store;
    Event start;
    int level, mode;
    bool ready;

    void Resolve() {
        auto menu = ub::FindObject("Class","TdGame.TdMenuGameInfo");
        store = ub::FindObject("Class","TdGame.UIDataStore_TdGameData");
        ready = menu && store && ub::FieldOffset(menu,"TdGameData") == 0x368 &&
            start.Load("TdGame.UIDataStore_TdGameData.StartGame",0x1148D50,
                {{"LevelName",level,12},{"GameMode",mode,12}}) &&
            At<WORD>(start.fn,0xA2) == 56 && level == 0 && mode == 24 &&
            ub::FieldOffset(start.fn,"bShouldSaveCheckpointProgress") == 48 &&
            ub::FieldOffset(start.fn,"bAllowSPLevelAchievements") == 52 &&
            ub::Same(0x114AB80,"\x55\x8B\xEC\x6A\xFF\x68\x58\xD6\x9C\x01",10,"map event") &&
            ub::Same(0x10EA7C0,"\x6A\xFF\x68\xE9\x6D\x9C\x01",7,"list packages") &&
            ub::Same(0x40C270,"\x55\x8B\xEC\x6A\xFF\x68\xB8\x0B\x8C\x01",10,"release package list");
        if (!ready) Log("SKIP custom maps: unexpected game data or package cache");
    }
    void* OfflineStore() const {
        auto game = ready ? offlineMenu() : nullptr;
        if (!game) return nullptr;
        auto data = At<void*>(game,0x368);
        return Callable(data) && ub::ClassOf(data) == store ? data : nullptr;
    }
    bool List(MapList& maps) const {
        if (!OfflineStore()) return false;
        // Use the same package cache as travel. It already knows all search
        // roots and overrides. No disk walk, and no retained engine pointers.
        auto cache = ub::Global<void*>(0x200E450);
        if (!cache || ub::VT(cache,0xC) != 0x10EA7C0) {
            Log("SKIP custom maps: package list unavailable");
            return false;
        }
        struct Files { String* data; int num, max; } files{};
        using ListFiles = Files*(__thiscall*)(void*,Files*);
        using Release = void(__thiscall*)(Files*);
        ((ListFiles)ub::VT(cache,0xC))(cache,&files);
        for (int i = 0; i < files.num; ++i) {
            auto& f = files.data[i];
            if (!f.data || f.num < 6 || f.num > f.max || f.data[f.num-1]) continue;
            auto name = CustomMap(f.data);
            if (!name.empty()) maps.names.push_back(std::move(name));
        }
        ((Release)0x40C270)(&files);
        maps.Sort();
        return !maps.names.empty();
    }
    bool Play(const wchar_t* name) const {
        auto data = OfflineStore();
        if (!data || At<uintptr_t>(start.fn,0xAC) != 0x1148D50) return false;
        // Load Level's story path with no checkpoint, URL, saves or achievements.
        constexpr wchar_t story[] = L"TdGame.TdSPStoryGame";
        int n = int(wcslen(name))+1;
        Params p;
        p.Put(level,String{name,n,n});
        p.Put(mode,String{story,_countof(story),_countof(story)});
        p.Call(data,start);
        return true;
    }
} launcher;

struct {
    Event create, insert, remove, visibility, enable, update, stack, resolve, arrows, text, bind, change;
    Event caption, setFocus, disableButton, askReset, scale, wrap;
    Event color, alignment;
    int orientation, factor, clip, tint, axis, align;
    void *main, *pause, *video, *entry, *safe;
    int initial, mainButton, pauseButton, templateScene, openingScene, mainSender, mainState, mark, bindIndex;
    int focusChild, barIndex, disabled, inputKey, inputEvent, opacity;
    Event setIndex, findString, isEnabled;
    int currentIndex, field, newIndex, findField, findText;
    int parent, cls, source, newChild, index, rename, existing, visible, enabled, docking, positions, nav, styles, value, markup, binding;
    int panel, options, bar, children, flags, tag, id, owner, scene, tab, targets, face, padding, position, bounds, forced;
    int labelText, labelSource, renderer, valueString, left, right, provider, dataSource, resolved, string, focus, changed, clicked;
    int name, outer, success, sender, state;
    void *button, *slider, *focusLabel, *label, *draw, *active, *focused, *panelClass;
} ui;

constexpr int maxStock = 8;
constexpr char activated[] = "TdGame.TdUIScene.SceneActivated";
constexpr char mainClick[] = "TdGame.TdUIScene_MainMenu.HandleButtonClicked";
constexpr char pauseClick[] = "TdGame.TdUIScene_PauseOptions.HandleOptionButton";
constexpr char finishOpen[] = "TdGame.TdUIScene.FinishOpenScene";
constexpr char mainFocus[] = "TdGame.TdUIScene_MainMenu.ButtonStateChange";
constexpr char videoInput[] = "TdGame.TdUIScene_VideoSettingsPC.HandleInputKey";

bool Resolve() {
    auto cls = [](const char* path) {
        void* c = ub::FindObject("Class", path);
        if (!c) Log("Menu: missing class %s", path);
        return c;
    };
    auto structure = [](const char* path) { return ub::FindObject("ScriptStruct", path); };
    ui.button = cls("TdGame.UITdOptionButton");
    ui.slider = cls("Engine.UISlider");
    ui.focusLabel = cls("TdGame.TdUIFocusLabel");
    ui.label = cls("Engine.UILabel");
    ui.draw = cls("Engine.UIComp_DrawString");
    ui.active = cls("Engine.UIState_Active");
    ui.focused = cls("Engine.UIState_Focused");
    ui.panelClass = cls("Engine.UIPanel");
    if (!ui.button || !ui.slider || !ui.focusLabel || !ui.label || !ui.draw || !ui.active || !ui.focused || !ui.panelClass) return false;
    ui.safe = cls("Engine.UISafeRegionPanel");
    ui.main = cls("TdGame.TdUIScene_MainMenu");
    ui.pause = cls("TdGame.TdUIScene_PauseOptions");
    ui.video = cls("TdGame.TdUIScene_VideoSettingsPC");
    ui.entry = cls("Engine.UILabelButton");
    auto script = [](const char* path, std::initializer_list<Arg> args) {
        return Fields(ub::FindObject("Function",path),path,args);
    };
    if (!ui.safe || !ui.main || !ui.pause || !ui.video || !ui.entry ||
        !script(activated,{{"bInitialActivation",ui.initial}}) ||
        !script(mainClick,{{"InButton",ui.mainButton}}) ||
        !script(pauseClick,{{"OptionButton",ui.pauseButton}}) ||
        !script(finishOpen,{{"SceneToOpen",ui.templateScene}}) ||
        !script(mainFocus,{{"Sender",ui.mainSender},{"NewlyActiveState",ui.mainState}}) ||
        !Fields(cls("TdGame.TdUIScene"),"TdUIScene",{{"PendingOpenScene",ui.openingScene}}) ||
        !Fields(ui.label,"UILabel",{{"Opacity",ui.opacity}}) ||
        !Fields(structure("Engine.UIRoot.InputEventParameters"),"InputEventParameters",
                {{"InputKeyName",ui.inputKey},{"EventType",ui.inputEvent}})) return false;
    int dock, navigation, hidden, value;
    if (!Fields(cls("TdGame.TdUIScene_OptionMenu"), "OptionMenu", {
            {"SettingsPanel", ui.panel}, {"OptionObjects", ui.options}, {"ButtonBar", ui.bar}}) ||
        !Fields(ui.button, "UITdOptionButton", {
            {"Children", ui.children}, {"bInitialized", ui.flags}, {"bHidden", hidden}, {"WidgetTag", ui.tag}, {"WidgetID", ui.id},
            {"Owner", ui.owner}, {"OwnerScene", ui.scene}, {"TabIndex", ui.tab}, {"DockTargets", dock},
            {"Position", ui.position}, {"RenderBounds", ui.bounds},
            {"NavigationTargets", navigation}, {"StringRenderComponent", ui.renderer},
            {"ArrowLeftButton", ui.left}, {"ArrowRightButton", ui.right}, {"DataProvider", ui.provider},
            {"DataSource", ui.dataSource}, {"__NotifyActiveStateChanged__Delegate", ui.focus},
            {"__OnValueChanged__Delegate", ui.changed}, {"__OnClicked__Delegate", ui.clicked},
            {"Name", ui.name}, {"Outer", ui.outer}}) ||
        !Fields(ui.label, "UILabel", {{"StringRenderComponent", ui.labelText}, {"DataSource", ui.labelSource}}) ||
        !Fields(ui.draw, "UIComp_DrawString", {{"ValueString", ui.valueString}}) ||
        !Fields(structure("Engine.UIRoot.UIDockingSet"), "UIDockingSet",
            {{"TargetWidget", ui.targets}, {"TargetFace", ui.face}, {"DockPadding", ui.padding}}) ||
        !Fields(structure("Engine.UIRoot.UIScreenValue_DockPadding"), "UIScreenValue_DockPadding", {{"PaddingValue", value}}) ||
        !Fields(structure("Engine.UIRoot.UINavigationData"), "UINavigationData", {{"ForcedNavigationTarget", ui.forced}}) ||
        !Fields(structure("Engine.UIRoot.UIDataStoreBinding"), "UIDataStoreBinding",
            {{"MarkupString", ui.string}, {"ResolvedDataStore", ui.resolved}})) return false;
    ui.targets += dock;
    ui.face += dock;
    ui.padding += dock + value;
    if (!Fields(structure("Engine.UIRoot.UIScreenValue_Bounds"), "UIScreenValue_Bounds", {{"Value", value}})) return false;
    ui.position += value;
    ui.forced += navigation;
    ui.labelSource += ui.string;
    ui.string += ui.dataSource;
    ui.resolved += ui.dataSource;
    if (hidden != ui.flags) { Log("Menu: widget flags are not where expected"); return false; }
    const bool quality = Fields(ui.button, "UITdOptionButton", {{"CurrentIndex",ui.currentIndex}}) &&
        ui.currentIndex == 0x454 &&
        Fields(structure("Engine.UIRoot.UIDataStoreBinding"), "UIDataStoreBinding", {{"DataStoreField",ui.field}}) &&
        ui.isEnabled.Load("Engine.UIScreenObject.IsEnabled",0xC63650,{},true) &&
        ui.setIndex.Load("TdGame.UITdOptionButton.SetCurrentIndex",0x11B1280,{{"NewIndex",ui.newIndex}}) &&
        ui.findString.Load("TdGame.UIDataStore_TdStringList.FindStr",0x11B6D70,
                           {{"FieldName",ui.findField,8},{"SearchString",ui.findText,12}},true);
    if (!quality) return false;
    Log("Menu: classes and fields resolved");
    return ui.create.Load("Engine.UIScreenObject.CreateWidget", 0xADC210,
                {{"Owner", ui.parent}, {"WidgetClass", ui.cls}, {"WidgetArchetype", ui.source}}, true)
        && ui.insert.Load("Engine.UIScreenObject.InsertChild", 0xADC3B0,
                {{"NewChild", ui.newChild}, {"InsertIndex", ui.index}, {"bRenameExisting", ui.rename}}, true)
        && ui.remove.Load("Engine.UIScreenObject.RemoveChild", 0xC62CF0, {{"ExistingChild", ui.existing}}, true)
        && ui.visibility.Load("Engine.UIScreenObject.SetVisibility", 0x1148D50, {{"bIsVisible", ui.visible}})
        && ui.enable.Load("Engine.UIScreenObject.SetEnabled", 0xADCBD0, {{"bEnabled", ui.enabled}}, true)
        && ui.update.Load("Engine.UIScreenObject.RequestSceneUpdate", 0xC54850, {{"bDockingStackChanged", ui.docking},
                {"bPositionsChanged", ui.positions}, {"bNavLinksOutdated", ui.nav}, {"bWidgetStylesChanged", ui.styles}})
        && ui.stack.Load("Engine.UIScene.RebuildDockingStack", 0xAE70A0, {})
        && ui.resolve.Load("Engine.UIScene.ResolveScenePositions", 0xAE70D0, {})
        && ui.arrows.Load("TdGame.UITdOptionButton.UpdateArrowStates", 0x11B1200, {})
        && ui.text.Load("Engine.UIComp_DrawString.SetValue", 0xAFF120, {{"NewText", ui.value, 12}})
        && ui.bind.Load("Engine.UILabel.SetDataStoreBinding", 0xB03F20, {{"MarkupText", ui.markup, 12}, {"BindingIndex", ui.binding}})
        && ui.scale.Load("Engine.UIComp_DrawString.SetScale",0xAD5890,{{"Orientation",ui.orientation,1},{"NewScale",ui.factor}})
        && ui.color.Load("Engine.UIComp_DrawString.SetColor",0xAD53F0,{{"NewColor",ui.tint,16}})
        && ui.alignment.Load("Engine.UIComp_DrawString.SetAlignment",0xAD5670,{{"Orientation",ui.axis,1},{"NewAlignment",ui.align,1}})
        && ui.wrap.Load("Engine.UIComp_DrawString.SetWrapMode",0xAD5700,{{"NewClipMode",ui.clip,1}})
        && ui.caption.Load("Engine.UILabelButton.SetDataStoreBinding",0xB02450,{{"MarkupText",ui.mark,12},{"BindingIndex",ui.bindIndex}})
        && ui.setFocus.Load("Engine.UIScreenObject.SetFocusToChild",0xADD580,{{"ChildToFocus",ui.focusChild}},true)
        && ui.disableButton.Load("TdGame.TdUIButtonBar.DisableButton",0x1148D50,{{"ButtonIndex",ui.barIndex},{"bDisable",ui.disabled}})
        && ui.askReset.Load("TdGame.TdUIScene_OptionMenu.OnReset",0x1148D50,{})
        && ui.change.Load("TdGame.TdUIScene_OptionMenu.OnChange", 0x1148D50, {})
        && Fields(ub::FindObject("Function", "TdGame.TdUIScene_OptionMenu.OnProfileWriteComplete"), "OnProfileWriteComplete",
                {{"bSucceeded", ui.success}})
        && Fields(ub::FindObject("Function", "TdGame.TdUIScene_SubMenu.UpdateFocusLabelState"), "UpdateFocusLabelState",
                {{"Sender", ui.sender}, {"NewlyActiveState", ui.state}});
}

constexpr int top = 1, bottom = 3;
void*& Dock(void* obj, int face) { return ((void**)((char*)obj + ui.targets))[face]; }
void*& Nav(void* obj, int face) { return ((void**)((char*)obj + ui.forced))[face]; }
float Edge(void* obj, int face) { return At<float>(obj, ui.bounds + face * 4); }   // screen pixels, as of the last layout
float Height(void* obj) { return Edge(obj, bottom) - Edge(obj, top); }
float Center(void* obj) { return (Edge(obj, bottom) + Edge(obj, top)) / 2; }
bool Hidden(void* obj) { return At<unsigned>(obj, ui.flags) & 1; }
bool Contains(void* parent, void* child) {
    auto& a = At<Children>(parent, ui.children);
    if (!a.data || !child) return false;
    for (int i = 0; i < a.num; ++i) if (a.data[i] == child) return true;
    return false;
}
void Text(void* obj, const wchar_t* text, bool label = false) {
    Params p;
    int n = (int)wcslen(text) + 1;
    p.Put(label ? ui.markup : ui.value, String{text, n, n});
    if (label) p.Put(ui.binding, -1);
    p.Call(obj, label ? ui.bind : ui.text);
}
void Capitals(void* obj, const wchar_t* text, bool label = false) {   // like the rest of the page
    wchar_t w[64];
    wcsncpy_s(w, text, _TRUNCATE);
    CharUpperW(w);
    Text(obj, w, label);
}
void Update(void* panel) {
    Params p;
    for (int off : {ui.docking, ui.positions, ui.nav, ui.styles}) p.Put(off, 1);
    p.Call(panel, ui.update);
}
bool Missing(const char* what) {
    Log("Menu: missing or incompatible %s", what);
    return false;
}

struct Label { char text[64]; };
Label NameOf(void* obj, int off) {
    Label l{};
    if (!obj) return {"-"};
    Name n = At<Name>(obj, off);
    char* entry = n.index >= 0 && n.index < ub::Global<int>(names + 4) ? ub::Global<char**>(names)[n.index] : nullptr;
    if (!entry) return {"?"};
    int len = 0;
    for (auto w = (const wchar_t*)(entry + 0x10); *w && len < 52; ++w) l.text[len++] = (char)*w;
    if (n.number) sprintf_s(l.text + len, sizeof l.text - len, "_%d", n.number - 1);
    return l;
}
Label NameOf(void* obj) { return NameOf(obj, ui.name); }
bool Has(const char* text, const char* part) {
    for (size_t n = strlen(part); *text; ++text) if (!_strnicmp(text, part, n)) return true;
    return false;
}
Label SourceOf(void* label) {                                   // where its text comes from, like <Strings:TdGameUI.TdGameSettings.UnitDesc>
    Label l{};
    auto s = At<String>(label, ui.labelSource);
    int from = std::max(0, s.num - (int)sizeof l.text + 1);     // the end tells more than the start
    if (s.data) for (int i = from; i < s.num && s.data[i]; ++i) l.text[i - from] = (char)s.data[i];
    return l;
}
void* FindLabel(void* root, const char* part, bool source = false) {
    auto a = At<Children>(root, ui.children);
    for (int i = 0; i < a.num; ++i) {
        void* w = a.data[i];
        if (!w) continue;
        if (ub::IsA(w, ui.label) && !ub::IsA(w, ui.focusLabel) &&
            (source ? Has(SourceOf(w).text, part) : Has(NameOf(w).text, part) || Has(NameOf(w, ui.tag).text, part))) return w;
        if (void* found = FindLabel(w, part, source)) return found;
    }
    return nullptr;
}
// The whole page in the log, for a page that is not as expected.
void Dump(void* root, int depth = 0) {
    auto a = At<Children>(root, ui.children);
    for (int i = 0; i < a.num; ++i) if (void* w = a.data[i]) {
        Log("Menu: %*s%s %s%s at %.0f,%.0f-%.0f,%.0f top: face %d of %s, padding %.3f type %d, own %.3f type %d", depth * 2, "",
            NameOf(ub::ClassOf(w)).text, NameOf(w).text, Hidden(w) ? " (hidden)" : "", Edge(w, 0), Edge(w, 1), Edge(w, 2), Edge(w, 3),
            At<BYTE>(w, ui.face + top), NameOf(Dock(w, top)).text, At<float>(w, ui.padding + top * 4), At<BYTE>(w, ui.padding + 16 + top),
            At<float>(w, ui.position + top * 4), At<BYTE>(w, ui.position + 16 + top));
        if (ub::IsA(w, ui.label)) Log("Menu: %*s  text from %s", depth * 2, "", SourceOf(w).text);
        if (depth < 6) Dump(w, depth + 1);
    }
}

// Use a widget's real name and owner, never its localized caption.
void* Child(void* owner, const char* name, void* cls) {
    if (!owner) return nullptr;
    void* found = nullptr;
    auto kids = At<Children>(owner, ui.children);
    for (int i = 0; i < kids.num; ++i) {
        auto child = kids.data[i];
        if (child && !_stricmp(NameOf(child).text, name)) {
            if (found || !Callable(child) || !ub::IsA(child,cls)) return nullptr;
            found = child;
        }
    }
    return found;
}

void Visible(void* widget, bool visible) {
    Params p;
    p.Put(ui.visible,int(visible));
    p.Call(widget,ui.visibility);
}
void Anchor(void* copy, int side, void* target, int edge, float offset) {
    Dock(copy,side) = target;
    At<BYTE>(copy,ui.face + side) = BYTE(edge);
    At<BYTE>(copy,ui.padding + 16 + side) = 1; // UIPADDINGEVAL_PercentTarget
    At<float>(copy,ui.padding + 4 * side) = offset;
}

// GObjects can release (and later reuse) a slot at any GC. Store only a slot
// and the generated instance name for controls on the two parent scenes.
struct Widget {
    int slot;
    Name name;
    void Remember(void* w) { slot = At<int>(w,4); name = At<Name>(w,ui.name); }
    void* Get(void* scene) const {
        if (slot <= 0 || slot >= ub::Global<int>(objects + 4)) return nullptr;
        void* obj = ub::Global<void**>(objects)[slot];
        if (!obj || memcmp(&At<Name>(obj,ui.name),&name,sizeof name) != 0 ||
            (!ub::IsA(obj,ui.entry) && !ub::IsA(obj,ui.label))) return nullptr;
        return At<void*>(obj,ui.scene) == scene ? obj : nullptr;
    }
};
void* CopyWidget(void* panel, void* source, void* cls) {
    Params p;
    p.Put(ui.parent,panel);
    p.Put(ui.cls,cls);
    p.Put(ui.source,source);
    p.Call(panel,ui.create);
    auto copy = At<void*>(p.bytes,ui.create.result);
    if (!Callable(copy) || ub::ClassOf(copy) != cls || At<void*>(copy,ui.outer) != panel ||
        At<void*>(copy,ui.owner) || At<void*>(copy,ui.scene) || Contains(panel,copy) ||
        At<Children>(copy,ui.children).num) return nullptr;
    At<Name>(copy,ui.tag) = At<Name>(copy,ui.name);
    memset((char*)copy + ui.id,0,16);
    return copy;
}
bool InsertWidget(void* panel, void* copy) {
    Params p;
    p.Put(ui.newChild,copy);
    p.Put(ui.index,-1);
    p.Put(ui.insert.result,-1);
    p.Call(panel,ui.insert);
    return At<int>(p.bytes,ui.insert.result) >= 0 && Contains(panel,copy) && At<void*>(copy,ui.owner) == panel;
}
void RemoveWidget(void* panel, void* copy) {
    if (!Contains(panel,copy)) return;
    Params p;
    p.Put(ui.existing,copy);
    p.Call(panel,ui.remove);
}
bool PresetsEnabled() {
    auto m = ub::Registered("GraphicsEffects");
    return m && m->on;
}

struct Entry {
    Widget button, video, hint;
    bool pending;

    bool Install(void* scene, bool pause) {
        *this = {};
        auto safe = Child(scene,"SafeRegionPanel",ui.safe);
        auto panel = Child(safe,pause ? "ContentPanel" : "OptionsPanel",ui.panelClass);
        if (!panel || At<Children>(panel,ui.children).num != (pause ? 7 : 5)) return false;
        auto source = Child(panel,"GameSettingsButton",ui.entry);
        auto pad = Child(panel,pause ? "GamepadSettingsButton" : "GamepadButton",ui.entry);
        auto target = Child(panel,pause ? "VideoSettingsButton" : "VideoButton",ui.entry);
        auto label = Child(pause ? panel : safe,pause ? "SectionLabel" : "DescriptionLabel",ui.label);
        auto controls = Child(panel,pause ? "ControlsSettingsButton" : "ControlsButton",ui.entry);
        auto audio = Child(panel,pause ? "AudioSettingsButton" : "AudioButton",ui.entry);
        void* chain[] = {source,controls,audio,target,pad};
        for (auto w : chain) {
            if (!w || At<void*>(w,ui.scene) != scene || At<void*>(w,ui.owner) != panel ||
                At<Delegate>(w,ui.clicked).object != scene ||
                _stricmp(NameOf(w,ui.clicked+4).text,pause ? "OnOptionButtonClicked" : "OnPanelButton_Clicked")) return false;
        }
        for (int i = 1; i < int(std::size(chain)); ++i) {
            if (Nav(chain[i-1],top) != chain[i] || Nav(chain[i],bottom) != chain[i-1] ||
                Dock(chain[i],top) != chain[i-1] || At<BYTE>(chain[i],ui.face + top) != top ||
                At<BYTE>(chain[i],ui.padding + 16 + top) != 1 || At<float>(chain[i],ui.padding + 4) != -1) return false;
        }
        if (!label || (!pause && (At<Delegate>(source,ui.focus).object != scene ||
            _stricmp(NameOf(source,ui.focus+4).text,"ButtonStateChange"))) ||
            Nav(source,bottom) != pad || Nav(pad,top) != source ||
            Dock(source,top) != panel || At<BYTE>(source,ui.face + top) != bottom ||
            At<BYTE>(source,ui.padding + 16 + top) != 1 || Dock(source,bottom) != panel ||
            At<BYTE>(source,ui.face + bottom) != bottom) return Missing("Options widgets");
        float offset = At<float>(source,ui.padding + top * 4);
        if (!(offset < -.12f && offset > -.14f)) return false;
        auto copy = CopyWidget(panel,source,ui.entry);
        auto desc = CopyWidget(panel,label,ui.label);
        if (!copy || !desc) return Missing(copy ? "description copy" : "button copy");
        At<int>(copy,ui.tab) = At<int>(source,ui.tab) + 1;
        if (pause) {
            Anchor(desc,top,panel,bottom,.065f);
            Anchor(desc,bottom,panel,bottom,.40f);
        } else {
            Anchor(desc,0,panel,0,.04f);
            Anchor(desc,2,panel,2,-.04f);
            Anchor(desc,top,panel,top,0);
            Anchor(desc,bottom,panel,top,.24f);
        }
        auto draw = At<void*>(desc,ui.labelText);
        if (!Callable(draw) || !ub::IsA(draw,ui.draw) || At<void*>(draw,ui.outer) != desc) return false;
        if (!InsertWidget(panel,copy) || !InsertWidget(panel,desc)) {
            RemoveWidget(panel,desc);
            RemoveWidget(panel,copy);
            return false;
        }
        At<Delegate>(copy,ui.clicked) = At<Delegate>(source,ui.clicked);
        At<Delegate>(copy,ui.focus) = At<Delegate>(source,ui.focus);
        Params p;
        p.Put(ui.mark,String{L"UNBOUND",8,8});
        p.Put(ui.bindIndex,-1);
        p.Call(copy,ui.caption);
        if (!pause) {
            struct Color { float r,g,b,a; };
            Params tint, align;
            tint.Put(ui.tint,Color{1,1,1,1});
            tint.Call(draw,ui.color);
            align.Put(ui.axis,BYTE(0));
            align.Put(ui.align,BYTE(0));
            align.Call(draw,ui.alignment);
        }
        Params wrap;
        wrap.Put(ui.clip,BYTE(3));
        wrap.Call(draw,ui.wrap);
        if (pause) for (BYTE axis = 0; axis < 2; ++axis) {
            Params scale;
            scale.Put(ui.orientation,axis);
            scale.Put(ui.factor,.65f);
            scale.Call(draw,ui.scale);
        }
        Text(desc,pause ? L"Unbound adds frame rate, graphics, glass, input and more." :
             L"Frame rate, graphics, glass, input and more. Everything this mod adds.",true);
        At<float>(desc,ui.opacity) = 1;
        Visible(desc,pause);
        Nav(source,bottom) = copy;
        Nav(copy,top) = source;
        Nav(copy,bottom) = pad;
        Nav(pad,top) = copy;
        // Some Pause widgets measure their bottom from the next row's
        // bottom. Position both edges explicitly to avoid doubled heights.
        for (int i = 0; i < int(std::size(chain)); ++i) {
            Anchor(chain[i],top,panel,bottom,float(i+2)*offset);
            Anchor(chain[i],bottom,panel,bottom,float(i+1)*offset);
        }
        button.Remember(copy);
        video.Remember(target);
        hint.Remember(desc);
        Update(panel);
        Log("Menu: UNBOUND entry in %s",pause ? "Pause Options" : "Main Options");
        return true;
    }
} entries[2];

void EntryFocus(ub::ScriptCall& c) {
    c.original();
    auto& e = entries[0];
    if (auto desc = e.hint.Get(c.self)) {
        auto state = c.local<void*>(ui.mainState);
        bool show = c.local<void*>(ui.mainSender) == e.button.Get(c.self) &&
                    (ub::IsA(state,ui.focused) || ub::IsA(state,ui.active));
        auto sender = c.local<void*>(ui.mainSender);
        if (sender == e.button.Get(c.self) && show == Hidden(desc)) Visible(desc,show);
    }
}

// Keep the game's own accept sound, transitions and deferred scene creation.
// Pass the existing Video button to the two stock dispatchers just for this call.
void Click(ub::ScriptCall& c) {
    bool pause = ub::IsA(c.self,ui.pause);
    auto& e = entries[pause];
    auto& sender = c.local<void*>(pause ? ui.pauseButton : ui.mainButton);
    auto original = sender;
    auto target = e.video.Get(c.self);
    e.pending = target && original && original == e.button.Get(c.self);
    if (e.pending) sender = target;
    c.original();
    sender = original;
    if (e.pending && !c.field<void*>(ui.openingScene)) e.pending = false;
}
// Only extend Video when it came from a validated pair of Options buttons.
PageId opening = pageCount;
void Opening(ub::ScriptCall& c) {
    auto before = opening;
    opening = pageCount;
    auto& e = entries[ub::IsA(c.self,ui.pause)];
    if (e.button.Get(c.self) && e.video.Get(c.self)) {
        if (ub::IsA(c.local<void*>(ui.templateScene),ui.video)) opening = e.pending ? Unbound : Video;
        e.pending = false;
    }
    c.original();
    opening = before;
}

struct Row {
    void *button, *caption, *text;
    int item;                                                   // index into settings
    bool inserted;
    const Setting& Spec() const {
        return item == selector ? sectionRow : item == presetRow ? presetSpec : item == mapRow ? mapSpec : settings[item];
    }
    bool Prepare(void* panel, void* source, int tab) {
        Params p;
        p.Put(ui.parent, panel);
        p.Put(ui.cls, ui.button);
        p.Put(ui.source, source);
        p.Call(panel, ui.create); // NAME_None asks the engine for a unique object name.
        button = At<void*>(p.bytes, ui.create.result);
        if (!Callable(button) || ub::ClassOf(button) != ui.button || At<void*>(button, ui.outer) != panel ||
            Contains(panel, button)) return Missing("new option button");
        if (At<void*>(button, ui.owner) || At<void*>(button, ui.scene) || (At<unsigned>(button, ui.flags) & 2))
            return Missing("detached widget ownership");
        if (At<void*>(button, ui.provider) || At<void*>(button, ui.resolved)) return Missing("empty data provider");
        text = At<void*>(button, ui.renderer);
        if (!Callable(text) || !ub::IsA(text, ui.draw) || At<void*>(text, ui.outer) != button)
            return Missing("option text renderer");
        auto& a = At<Children>(button, ui.children);
        if (a.num < 3 || !a.data) return Missing("option children");
        for (int i = 0; i < a.num; ++i) {
            void* child = a.data[i];
            if (!child || At<void*>(child, ui.outer) != button) return Missing("cloned child ownership");
            for (int face = 0; face < 4; ++face) if (Dock(child, face) == source) return Missing("cloned child docking");
            if (!caption && ub::IsA(child, ui.focusLabel)) caption = child;
            memset((char*)child + ui.id, 0, 16);                // Initialize assigns fresh WIDGET_IDs.
        }
        void* left = At<void*>(button, ui.left);
        void* right = At<void*>(button, ui.right);
        if (!Callable(caption) || !Contains(button, left) || !Contains(button, right) || left == right) return Missing("arrows or label");
        void* labelText = At<void*>(caption, ui.labelText);
        if (!ub::IsA(labelText, ui.draw) || At<void*>(labelText, ui.outer) != caption)
            return Missing("cloned label renderer");
        // Drop the cloned profile binding before initialization. Keep the engine's own allocation for destruction.
        auto& markup = At<String>(button, ui.string);
        if (markup.data && markup.data == At<String>(source, ui.string).data) return Missing("private binding storage");
        markup.num = 0;
        At<Delegate>(button, ui.changed) = {};
        At<Name>(button, ui.tag) = At<Name>(button, ui.name);
        At<int>(button, ui.tab) = tab;
        memset((char*)button + ui.id, 0, 16);
        // Anchor copies to the panel itself. This avoids a chain of dependent
        // calculations every time the scene changes size.
        for (int side : {0, top, 2, bottom}) Anchor(button, side, panel, side & 1, 0);
        return true;
    }
    bool Insert(void* panel, void* scene, void* source) {
        Params p;
        p.Put(ui.newChild, button);
        p.Put(ui.index, -1);
        p.Put(ui.rename, 0);
        p.Put(ui.insert.result, -1);
        p.Call(panel, ui.insert);
        int index = At<int>(p.bytes, ui.insert.result);
        inserted = Contains(panel, button);
        if (index < 0 || !inserted || At<void*>(button, ui.owner) != panel ||
            At<void*>(button, ui.scene) != scene || !(At<unsigned>(button, ui.flags) & 2))
            return Missing("initialized panel child");
        void* labelText = At<void*>(caption, ui.labelText);
        if (At<void*>(button, ui.provider) || At<void*>(button, ui.resolved) || !At<void*>(text, ui.valueString) ||
            !labelText || !At<void*>(labelText, ui.valueString)) return Missing("unbound text components");
        for (int arrow : {ui.left, ui.right}) {
            void* child = At<void*>(button, arrow);
            if (!child || At<Delegate>(child, ui.clicked).object != button) return Missing("click delegate");
        }
        // The submenu's label registration ran before the new controls existed.
        At<Delegate>(button, ui.focus) = At<Delegate>(source, ui.focus);
        Params on;                                              // while paused the game greys out its video options, also our template
        on.Put(ui.enabled, 1);
        on.Call(button, ui.enable);

        return true;
    }
    void Remove(void* panel) {
        if (!inserted || !Contains(panel, button)) return;
        Params p;
        p.Put(ui.existing, button);
        p.Call(panel, ui.remove);
        if (Contains(panel, button)) {
            Log("Menu: RemoveChild %s FAILED, hiding orphan", NameOf(button).text);
            Params hide;
            hide.Put(ui.visible, 0);
            hide.Call(button, ui.visibility);
        }
    }
};

struct StockVideo {
    void *texture, *quality, *aa, *physx, *text;
    int samples, keptAA;
    bool nativeUltra;
    bool Enabled() const {
        if (!quality) return false;
        Params p;
        p.Call(quality,ui.isEnabled);
        return At<int>(p.bytes,ui.isEnabled.result) != 0;
    }
    void Refresh() const {
        if (Enabled()) Params{}.Call(quality,ui.arrows);
    }
    int Index(void* w) const { return At<int>(w, ui.currentIndex); }
    void Set(void* w, int index) const {
        Params p;
        p.Put(ui.newIndex, index);
        p.Call(w,ui.setIndex);
        if (w != quality || Enabled()) Params{}.Call(w,ui.arrows);
    }
    bool Init(void* tex, void* gfx, void* smoothing, void* physics) {
        void* store = At<void*>(gfx, ui.resolved);
        if (!Callable(store) || !ub::IsA(store,ub::FindObject("Class","TdGame.UIDataStore_TdStringList"))) return false;
        auto bound = [store](void* w, const char* field) {
            return ub::IsA(w,ui.button) && At<void*>(w,ui.resolved) == store &&
                !_stricmp(NameOf(w,ui.dataSource + ui.field).text,field);
        };
        if (!bound(tex,"TextureDetail") || !bound(gfx,"GraphicsQuality") ||
            !bound(smoothing,"Antialiasing") || !bound(physics,"PhysXSupport")) return false;
        text = At<void*>(gfx,ui.renderer);
        if (!Callable(text) || !At<void*>(text,ui.valueString)) return false;
        texture = tex;
        quality = gfx;
        aa = smoothing;
        physx = physics;
        Params p;
        p.Put(ui.findField,At<Name>(aa,ui.dataSource+ui.field));
        p.Put(ui.findText,String{L"4X",3,3});
        p.Call(store,ui.findString);
        samples = At<int>(p.bytes,ui.findString.result);
        keptAA = Index(aa);
        Log("Menu: quality controls at %d/%d/%d/%d, 4X at %d, enabled %d",Index(texture),Index(quality),keptAA,Index(physx),samples,Enabled());
        return true;
    }
    StockValues Read() const { return {Index(texture),Index(quality),Index(aa),Index(physx)}; }
    void Write(StockValues v) const {
        if (Index(texture)!=v.texture) Set(texture,v.texture);
        if (Index(quality)!=v.quality) Set(quality,v.quality);
        if (Index(aa)!=v.aa) Set(aa,v.aa);
        if (Index(physx)!=v.physx) Set(physx,v.physx);
    }
    bool Matches(Preset p) const {
        return quality && Read() == StockValues{highest,highest,Samples(p,samples,keptAA,nativeUltra),1};
    }
    bool Try(Preset p, Preset previous) {
        // Right from Highest goes through Frames (AA off) on the way to Ultra.
        // Remember the player's choice through that intermediate step.
        if (previous == Custom) keptAA = Index(aa);
        return TryStockPreset(Samples(p,samples,keptAA,nativeUltra),[this]{return Read();},[this](StockValues v){Write(v);});
    }
};

int lastGroup = Performance;
void PostTick(float);
void Watch(bool active) {
    if (auto m = ub::Registered("Menu")) m->postTick = active ? PostTick : nullptr;
}

struct Page : Changes {
    MapList maps;
    Preset initialPreset;
    StockVideo video;
    StockValues original;
    void *scene, *panel, *bar, *description;
    int slot;
    Name instance;
    PageId id;
    Tabs tabs;
    Row rows[count + 2];
    Row* focus;
    int section, showing, added;
    int previous[count];
    bool linked, qualityFocus, cityHelp, snapshot;
    int again, captionTicks;
    ub::city::Progress described;
    const char* Title() const { return id == Video ? "Video" : "UNBOUND"; }
    bool Alive() const {
        return scene && slot > 0 && ub::Global<int>(objects + 4) > slot && ub::Global<void**>(objects)[slot] == scene &&
            ub::ClassOf(scene) == ui.video && !memcmp(&At<Name>(scene,ui.name),&instance,sizeof instance);
    }
    Row* Find(void* widget) {
        if (linked) for (int i = 0; i < showing; ++i) if (rows[i].button == widget) return &rows[i];
        return nullptr;
    }
    void Preview(int i) {
        if (!listeners[i]) return;
        const char* v = edits[i].Current(settings[i]).value;
        Log("Menu: preview %s = %s",settings[i].key,v);
        ApplyValue(i,v);
    }
    void Load() {
        int hz = id == Unbound ? MonitorHz() : 0;
        bool city = CityAvailable(), sony = SonyAvailable();
        auto enabled = [](const char* name) {
            auto module = ub::Registered(name);
            return module && module->on;
        };
        const bool fsr = enabled("Fsr31") && enabled("TemporalInputs") && enabled("GraphicsEffects") &&
            ub::CfgBool("Graphics","ReadableDepth",true) &&
            ub::CanSmooth(ub::Smoothing::Fsr31,ub::Global<IDirect3DDevice9*>(0x2079CCC));
        probeRow = -1;
        probeTime = 0;
        video.nativeUltra = nativeUltra = preferNativeUltra && fsr && enabled("EdgeSmoothing");
        for (int i = 0; i < count; ++i) {
            const auto& s = settings[i];
            used[i] = tabs.available[i] && (id == Unbound || s.scope == Video ||
                (nativeUltra && !strcmp(s.key,"SceneScale")));
            if (!used[i]) continue;
            char value[256];
            bool legacy = s.mode == Prompts && !ub::CfgBool("Input","PromptsFollowDevice",true);
            ub::CfgStr(s.section,s.key,legacy ? "stock" : s.fallback,value,sizeof value);
#ifdef UB_RELEASE
            constexpr bool locked = false;                 // players have no test overrides
#else
            char env[160];
            sprintf_s(env,"UNBOUND_%s_%s",s.section,s.key);
            const bool locked = GetEnvironmentVariableA(env,nullptr,0) != 0;
#endif
            edits[i].Begin(s,value,hz,locked,city,sony,fsr);
            if (fsr && id == Unbound && s.choices == smoothingMethods) probeRow = i;
        }
        if (video.quality) {
            original = video.Read();
            char saved[32];
            ub::CfgStr("Menu","Preset","",saved,sizeof saved);
            for (auto p : {Frames,Ultra}) if (!_stricmp(saved,presets[p].value) && Matches(p) && video.Matches(p)) preset = p;
            Log("Menu: %s preset %s",Title(),preset == Custom ? "custom" : presets[preset].value);
        }
    }
    void Finish(bool save) {
        Changes::Finish(save,save,nullptr,video.quality != nullptr,[this](Preset p){ return video.Matches(p); });
    }
    bool Pending() const {
        if (preset != initialPreset || (video.quality && !(video.Read() == original))) return true;
        for (int i = 0; i < count; ++i) if (used[i] && edits[i].Dirty()) return true;
        return false;
    }
    void Describe() {
        cityHelp = false;
        if (qualityFocus || (focus && focus->item == presetRow)) {
            wchar_t help[384];
            swprintf_s(help,L"%s%s%s",qualityFocus ? L"After Highest, choose Unbound Frames or Ultra. " : L"",
                       presetSpec.help,RestartPending() ? L" Save and restart to apply all changes." : L"");
            Text(description,help,true);
            return;
        }
        if (!focus) return;
        int i = focus->item;
        if (i == selector) { Text(description,sectionRow.help,true); return; }
        wchar_t help[256];
        if (i == mapRow) {
            swprintf_s(help,L"%s%s%s",maps.selected ? maps.Current() : L"",maps.selected ? L". " : L"",
                       Pending() ? L"Save or discard your settings before starting a map." : mapSpec.help);
            Text(description,help,true);
            return;
        }
        const wchar_t* tip = settings[i].choices == glass && edits[i].options == 4 ?
            L"Mirror follows your view. All buildings looks best and costs the most." : settings[i].help;
        wchar_t status[96], mouseStatus[160];
        if (settings[i].choices == mouseSpeeds.items) tip = MouseHelp(settings[i], mouseStatus);
        if (settings[i].choices == glass && edits[i].options == 4 && edits[i].selected == 3) {
            cityHelp = true;
            described = ub::Shared().cityProgress.load();
            tip = described.Text(status);
        }
        swprintf_s(help,L"%s%s%s%s",tip,settings[i].mode == Restart ? L" Applies after a restart." : L"",
                   edits[i].locked ? L" Set by an environment variable." : L"",
                   Idle(i) ? L" Inactive while Radio on controller is Off." : L"");
        Text(description,help,true);
    }
    void Draw(Row& row) {
        Capitals(row.text,row.item == selector ? sections[section].caption :
                 row.item == mapRow ? maps.Current() :
                 row.item == presetRow ? presets[preset].caption : edits[row.item].Current(row.Spec()).caption);
        Params{}.Call(row.button,ui.arrows);
    }
    void Caption() {
        if (id == Video && preset != Custom) Text(video.text,presets[preset].caption);
    }
    void Draw() {
        for (int i = 0; i < showing; ++i) Draw(rows[i]);
        if (id == Video && preset != Custom) { Caption(); captionTicks = 2; }
    }
    void Drop() {
        if (preset == Custom) return;
        preset = Custom;
        snapshot = false;
        captionTicks = 0;
        if (id == Video) video.Set(video.quality,video.Index(video.quality)); // repaint localized quality
        else if (section == Performance) Draw(rows[1]);
        Log("Menu: custom graphics");
    }
    void Reset() {
        maps.selected = 0;
        Drop();
        if (id == Unbound && video.quality) video.Write(original);
        for (int i = 0; i < count; ++i) if (used[i]) {
            auto& e = edits[i];
            int old = e.selected;
            if (id == Unbound) e.Reset(settings[i]);
            else e.Cancel(); // stock Video defaults must never reset our INI
            if (old != e.selected) Preview(i);
        }
        Log("Menu: %s defaults staged",Title());
        Draw();
        Describe();
    }
    bool CanChoose() const {
        return preset != Custom || Allows(Frames) || Allows(Ultra);
    }
    void Quality(int step) {
        auto attempt = [this](Preset p){ return video.Try(p,preset); };
        Preset choice = Custom;
        if (id == Video) {
            if (!video.Enabled()) return;
            int next = NextQuality(video.Index(video.quality),step,attempt);
            if (next <= highest) { preset = Custom; video.Set(video.quality,next); }
            else choice = Preset(next - highest);
        } else {
            StockValues before = video.Read();
            choice = NextPreset(step,attempt);
            if (choice == preset) return;
            if (preset == Custom) {
                for (int i = 0; i < count; ++i) previous[i] = edits[i].selected;
                beforePreset = before;
                snapshot = true;
            }
            if (choice == Custom) {
                if (snapshot) {
                    video.Write(beforePreset);
                    for (int i = 0; i < count; ++i) if (used[i] && edits[i].selected != previous[i]) {
                        edits[i].selected = previous[i];
                        Preview(i);
                    }
                }
                Drop();
            }
        }
        if (choice != Custom) {
            Stage(choice,[this](int i){ Preview(i); });
            video.Refresh();
            auto v = video.Read();
            Log("Menu: staged %s, texture %d quality %d AA %d PhysX %d, restart %d",presets[choice].value,
                v.texture,v.quality,v.aa,v.physx,RestartPending());
        }
        Params{}.Call(scene,ui.change);
        Draw();
        Describe();
        again = 2;
    }
    StockValues beforePreset;
    int probeRow;
    double probeTime;
    void CheckMethods() {
        if (probeRow < 0 || section != Graphics || ub::Now() < probeTime) return;
        uint32_t mask;
        if (ub::UpscaleMethods(ub::Global<IDirect3DDevice9*>(0x2079CCC),mask) == S_FALSE) {
            probeTime = ub::Now() + .1;
            return;
        }
        if (mask) {
            edits[probeRow].Offer(settings[probeRow],mask);
            Log("Menu: upscaler mask %u",mask);
            Draw();
        }
        probeRow = -1;
    }
    void Show(int next) {
        lastGroup = section = next;
        auto& visible = tabs.list[section];
        int old = showing;
        showing = visible.num;
        for (int i = 0; i < added; ++i) {
            Row& row = rows[i];
            if (i < showing) {
                row.item = visible.items[i];
                Capitals(row.caption,row.Spec().title,true);
                Nav(row.button,top) = rows[Cycle(i,showing,-1)].button;
                Nav(row.button,bottom) = rows[Cycle(i,showing,1)].button;
            }
            if ((i < showing) != (i < old)) Visible(row.button,i < showing);
        }
        Draw();
        Focus(rows[0].button);
        Log("Menu: group %d, %d rows",section + 1,showing);
    }
    void Focus(void* widget) {
        cityHelp = false;
        focus = Find(widget);
        qualityFocus = id == Video && widget == video.quality;
        again = focus || qualityFocus ? 2 : 0;
        if (again) {
            Log("Menu: focus %s",qualityFocus ? "GraphicsQuality" : focus->Spec().key);
            Describe();
        }
    }
    void Step(Row& row, int step) {
        if (row.item == selector) { Show(tabs.Next(section,step)); return; }
        focus = &row;
        again = 2;
        if (row.item == presetRow) { Quality(step); return; }
        if (row.item == mapRow) {
            maps.Step(step);
            Draw(row);
            Describe();
            return;
        }
        auto& e = edits[row.item];
        if (Frozen(row.item)) return;
        e.Step(step);
        if (row.Spec().scope == Video) Drop();
        Preview(row.item);
        Params{}.Call(scene,ui.change);
        Log("Menu: %s = %s",row.Spec().key,e.Current(row.Spec()).value);
        Draw(row);
        Describe();
    }
    void Tick() {
        if (!Alive()) { Close(false); return; }
        if (probeRow >= 0) CheckMethods();
        if (again && (focus || qualityFocus)) { --again; Describe(); }
        else if (cityHelp && focus && described != ub::Shared().cityProgress.load()) Describe();
        if (video.quality && preset != Custom) {
            if (!video.Matches(preset)) Drop();
            else if (captionTicks) { --captionTicks; Caption(); }
        }
    }

    bool Open(void* self, PageId which) {
        id = which;
        scene = self;
        slot = At<int>(self,4);
        instance = At<Name>(self,ui.name);
        panel = At<void*>(self,ui.panel);
        bar = At<void*>(self,ui.bar);
        auto a = At<Children>(scene,ui.options);
        if (!Alive() || !Callable(bar) || !Callable(panel) || !ub::IsA(panel,ui.panelClass) ||
            !a.data || a.num != maxStock) return Missing("stock Video scene");
        Params{}.Call(scene,ui.stack);
        Params{}.Call(scene,ui.resolve);
        void* stock[maxStock]{};
        for (int i = 0; i < maxStock; ++i) {
            void* w = a.data[i];
            if (!Callable(w) || !Contains(panel,w)) return Missing("stock widget");
            int k = i;
            for (; k && Center(stock[k-1]) > Center(w); --k) stock[k] = stock[k-1];
            stock[k] = w;
        }
        static constexpr const char* namesInOrder[] = {
            "BrightnessSlider", "ContrastSlider", "ResolutionOptionButton", "VerticalSyncOptionButton",
            "TextureDetailOptionButton", "GFXQualityOptionButton", "AntiAliasingOptionButton", "PhysXOptionButton"
        };
        static_assert(std::size(namesInOrder) == maxStock);
        for (int i = 0; i < maxStock; ++i)
            if (_stricmp(NameOf(stock[i]).text,namesInOrder[i]) || !ub::IsA(stock[i],i < 2 ? ui.slider : ui.button) ||
                (i && Center(stock[i])-Center(stock[i-1]) < 1))
                return Missing("stock column");
        if (At<Children>(panel,ui.children).num != maxStock + 2) return Missing("stock Video panel");
        description = FindLabel(self,"DescriptionLabel");
        if (!Callable(description)) return Missing("description");
        ub::ReloadSettings();
        bool offer = PresetsEnabled();
        if (offer && !video.Init(stock[4],stock[5],stock[6],stock[7])) return Missing("stock graphics controls");
        tabs.Build(offer,Present,id == Unbound && launcher.List(maps));
        if (tabs.largest < 0) return false;
        Load();
        initialPreset = preset;
        if (id == Video) {
            linked = true;
            video.Refresh();
            Draw();
            return true;
        }
        auto title = FindLabel(scene,"TitleLabel");
        auto minLabel = Child(panel,"MinLabel",ui.label);
        auto maxLabel = Child(panel,"MaxLabel",ui.label);
        auto source = stock[3];
        if (!title || !minLabel || !maxLabel || At<Delegate>(source,ui.focus).object != scene)
            return Missing("Video template");
        auto& visible = tabs.list[tabs.largest];
        for (int r = 0; r < visible.num; ++r) {
            Row& row = rows[added++];
            row.item = visible.items[r];
            if (!row.Prepare(panel,source,r + maxStock)) return false;
            auto y = Placement(r,visible.num);
            // Leave room for the bold, focused Exact chapter clock label.
            Anchor(row.button,0,panel,0,r == 0 ? .34f : .606f);
            Anchor(row.button,2,panel,0,.97f);
            Anchor(row.button,top,panel,top,y.start);
            Anchor(row.button,bottom,panel,top,y.end);
        }
        for (int r = 0; r < added; ++r) if (!rows[r].Insert(panel,self,source)) return false;
        Params{}.Call(scene,ui.stack);
        Params{}.Call(scene,ui.resolve);
        for (int r = 0; r < added; ++r) {
            auto button = rows[r].button;
            if (!(Height(button) > 1 && Edge(button,top) >= Edge(panel,top) &&
                  Edge(button,bottom) <= Edge(panel,bottom) + 1 &&
                  (!r || Edge(button,top) > Edge(rows[r-1].button,bottom)))) return Missing("UNBOUND row layout");
        }
        // Only now do we change the stock instance. Keep OptionObjects intact
        // for SetupCurrentSettings, the PhysX question and ApplyVideoSettings.
        for (auto w : stock) Visible(w,false);
        Visible(minLabel,false);
        Visible(maxLabel,false);
        Text(title,L"UNBOUND",true);
        Params defaults;
        defaults.Put(ui.barIndex,2);
        defaults.Put(ui.disabled,0);
        defaults.Call(bar,ui.disableButton);
        linked = true;
        showing = added;
        Show(tabs.Restore(lastGroup));
        Update(panel);
        Params select;
        select.Put(ui.focusChild,rows[0].button);
        select.Call(panel,ui.setFocus);
        Focus(rows[0].button);
        Log("Menu: UNBOUND opened, %d widgets",added);
        return true;
    }
    void Close(bool alive = true) {
        if (linked) Finish(false);
        linked = false;
        if (alive) for (int r = added - 1; r >= 0; --r) rows[r].Remove(panel);
        Log("Menu: %s closed, %d widgets, scene alive %d",Title(),added,alive);
        *this = {};
    }
} pages[pageCount];

Page* PageOf(void* scene) {
    for (auto& p : pages) if (p.linked && scene && p.scene == scene && p.Alive()) return &p;
    return nullptr;
}
Row* RowOf(void* widget, Page** page = nullptr) {
    auto& p = pages[Unbound];
    if (p.linked && p.Alive()) if (auto row = p.Find(widget)) {
        if (page) *page = &p;
        return row;
    }
    return nullptr;
}

// The native input path tests HasPrev/HasNext before firing OnMoveSelection. Leave the script events
// (including sound and repeat delay) and the arrow click delegates intact.
using HasFn = int(__fastcall*)(void*, void*);
using MoveFn = void(__fastcall*)(void*, void*);
HasFn oldPrev, oldNext;
MoveFn oldLeft, oldRight;
int CanMove(void* self, void* edx, HasFn stock) {
    Page* page;
    if (Row* row = RowOf(self,&page)) return row->item == selector ? page->tabs.num > 1 :
        row->item == presetRow ? page->CanChoose() : row->item == mapRow || !page->Frozen(row->item);
    if (pages[Video].linked && pages[Video].Alive() && self == pages[Video].video.quality) return pages[Video].video.Enabled();
    return stock(self, edx);
}
void Move(void* self, void* edx, int step, MoveFn stock) {
    Page* page;
    auto& v = pages[Video];
    if (Row* row = RowOf(self, &page)) page->Step(*row, step);
    else if (v.linked && v.Alive() && self == v.video.quality) v.Quality(step);
    else {
        stock(self, edx);
        if (v.linked && v.Alive() && v.preset != Custom && !v.video.Matches(v.preset)) v.Drop();
    }
}
int __fastcall Prev(void* self, void* edx) { return CanMove(self, edx, oldPrev); }
int __fastcall Next(void* self, void* edx) { return CanMove(self, edx, oldNext); }
void __fastcall Left(void* self, void* edx) { Move(self, edx, -1, oldLeft); }
void __fastcall Right(void* self, void* edx) { Move(self, edx, 1, oldRight); }

void Activate(ub::ScriptCall& c) {
    bool initial = c.local<int>(ui.initial) != 0;
    c.original();
    if (!initial) {
        if (auto p = PageOf(c.self)) p->Draw();
        return;
    }
    bool pause = ub::IsA(c.self,ui.pause);
    if (pause || ub::IsA(c.self,ui.main)) {
        Tabs tabs;
        tabs.Build(PresetsEnabled(),Present);
        if (tabs.num && !entries[pause].Install(c.self,pause)) Log("Menu: unexpected Options list, keeping stock menu");
        if (ub::CfgBool("Menu","Dump",false)) Dump(c.self);
        return;
    }
    if (opening == pageCount || !ub::IsA(c.self,ui.video) || (opening == Video && !PresetsEnabled())) return;
    auto id = opening;
    auto& p = pages[id];
    if (p.scene && !p.Alive()) p.Close(false);
    if (p.scene) { Log("Menu: already open, keeping stock menu"); return; }
    Log("Menu: opening %s",id == Video ? "Video" : "UNBOUND");
    bool ok = p.Open(c.self,id);
    if (ub::CfgBool("Menu","Dump",false)) Dump(c.self);
    if (ok) Watch(true);
    else {
        Log("Menu: incompatible Video scene, keeping stock menu");
        p.Close();
    }
}
void Focus(ub::ScriptCall& c) {
    void *sender = c.local<void*>(ui.sender), *state = c.local<void*>(ui.state);
    c.original();
    if (auto p = PageOf(c.self); p && (ub::IsA(state,ui.active) || ub::IsA(state,ui.focused))) p->Focus(sender);
}
void AskReset(ub::ScriptCall& c) {
    if (PageOf(c.self) == &pages[Unbound]) Params{}.Call(c.self,ui.askReset);
    else c.original();
}
// Paused Video consumes X before the options class can ask about Defaults.
// The copied scene uses the same question as the main menu.
void InputKey(ub::ScriptCall& c) {
    if (PageOf(c.self) == &pages[Unbound] && c.result) {
        struct Out { void* prop; void* addr; Out* next; };
        auto arg = At<Out*>(&c.f,0x18);
        auto& page = pages[Unbound];
        if (arg && arg->addr && At<BYTE>(arg->addr,ui.inputEvent) == 1 &&
            page.focus && page.focus->item == mapRow && page.maps.selected) {
            auto key = NameOf(arg->addr,ui.inputKey);
            if (!_stricmp(key.text,"Enter") || !_stricmp(key.text,"XboxTypeS_A")) {
                if (page.Pending()) page.Describe();
                else {
                    auto map = page.maps.Current();
                    page.maps.selected = 0;
                    page.Draw(*page.focus);
                    if (!launcher.Play(map)) Text(page.description,L"Custom maps require the offline main menu.",true);
                }
                *static_cast<int*>(c.result) = 1;
                return;
            }
        }
        if (arg && arg->addr && At<BYTE>(arg->addr,ui.inputEvent) == 1 &&
            !_stricmp(NameOf(arg->addr,ui.inputKey).text,"XboxTypeS_X")) {
            Params{}.Call(c.self,ui.askReset);
            *static_cast<int*>(c.result) = 1;
            return;
        }
    }
    c.original();
}
void Reset(ub::ScriptCall& c) {
    auto p = PageOf(c.self);
    if (p == &pages[Unbound]) Params{}.Call(c.self,ui.change);
    else c.original();
    if (p) p->Reset();
}
void Saved(ub::ScriptCall& c) {
    if (auto p = PageOf(c.self)) {
        if (c.local<int>(ui.success)) {
            Log("Menu: %s profile accepted",p->Title());
            p->Finish(true);
        } else Log("Menu: %s profile write failed, edits pending",p->Title());
    }
    c.original();
}
void Applied(ub::ScriptCall& c) {
    auto p = PageOf(c.self);
    if (p == &pages[Unbound] && (!p->video.quality || p->video.Read() == p->original)) return;
    c.original();
    // A confirmed PhysX change exits before the profile callback can run.
    if (p && p->linked && ub::Global<int>(exiting)) p->Finish(true);
}
void Cancel(ub::ScriptCall& c) {
    if (auto p = PageOf(c.self)) {
        Log("Menu: %s discard confirmed",p->Title());
        p->Finish(false);
    }
    c.original();
}
void Deactivate(ub::ScriptCall& c) {
    if (auto p = PageOf(c.self)) {
        p->Close();
        Watch(pages[Video].linked || pages[Unbound].linked);
    }
    if (ub::IsA(c.self,ui.main)) entries[0] = {};
    if (ub::IsA(c.self,ui.pause)) entries[1] = {};
    c.original();
}
void PostTick(float) {
    for (auto& p : pages) if (p.linked) p.Tick();
    if (!pages[Video].linked && !pages[Unbound].linked) Watch(false);
}


void Ready() {
    if (!PageEnabled()) { Log("Menu: page disabled"); return; }
    mouseTurnCm = (decltype(mouseTurnCm))ub::Want("MouseTurnCm");
    hasSpeaker = (decltype(hasSpeaker))ub::Want("Controller.HasSpeaker");
    hasExtras = (decltype(hasExtras))ub::Want("XInput.HasExtras");
    Log("Menu: checking UI contract");
    if (!Resolve()) { Log("Menu: unavailable, keeping stock settings"); return; }
    launcher.offlineMenu = (decltype(launcher.offlineMenu))ub::Want("Offline.MenuGame");
    if (launcher.offlineMenu) launcher.Resolve();
    // Activate last. Partial installations pass every call through.
    if (!ub::HookFn(0x126C1F0, (void*)Prev, (void**)&oldPrev, "\xF6\x81\x48\x04\x00\x00\x02", 7, "Menu HasPrevValue") ||
        !ub::HookFn(0x126C220, (void*)Next, (void**)&oldNext, "\x56\x8B\xF1\xF6\x86\x48\x04\x00\x00\x02", 10, "Menu HasNextValue") ||
        !ub::HookFn(0x126C260, (void*)Left, (void**)&oldLeft, "\x56\x8B\xF1\x83\xBE\xA0\x04\x00\x00\x00", 10, "Menu SetPrevValue") ||
        !ub::HookFn(0x126C2C0, (void*)Right, (void**)&oldRight, "\x56\x8B\xF1\x83\xBE\xA0\x04\x00\x00\x00", 10, "Menu SetNextValue")) {
        Log("Menu: arrow hooks failed, keeping stock settings");
        return;
    }
    if (!ub::HookScript("TdGame.TdUIScene.SceneDeactivated", Deactivate) ||
        !ub::HookScript("TdGame.TdUIScene_OptionMenu.OnCancelChanges", Cancel) ||
        !ub::HookScript("TdGame.TdUIScene_OptionMenu.OnProfileWriteComplete", Saved) ||
        !ub::HookScript("TdGame.TdUIScene_VideoSettingsPC.ApplyVideoSettings", Applied) ||
        !ub::HookScript("TdGame.TdUIScene_VideoSettingsPC.OnReset", AskReset) ||
        !ub::HookScript(videoInput, InputKey) ||
        !ub::HookScript("TdGame.TdUIScene_OptionMenu.DoReset", Reset) ||
        !ub::HookScript("TdGame.TdUIScene_SubMenu.UpdateFocusLabelState", Focus) ||
        !ub::HookScript(mainClick, Click) || !ub::HookScript(pauseClick, Click) ||
        !ub::HookScript(mainFocus, EntryFocus) || !ub::HookScript(finishOpen, Opening) ||
        !ub::HookScript(activated, Activate)) {
        Log("Menu: script hooks failed, keeping stock settings");
        return;
    }
    Log("Menu: ready, %d groups, up to %d settings",tabCount,count);
}
} // namespace

namespace ub {
// Test tours exercise the same live listener as the row, without writing settings.
bool TourPreview(const char* key, const char* value) {
    for (int i = 0; i < count; ++i) {
        const auto& s = settings[i];
        if (!listeners[i] || _stricmp(s.key, key)) continue;
        int n = s.count - (s.choices == glass && !CityAvailable()) - (s.mode == Prompts && !SonyAvailable());
        for (int j = 0; j < n; ++j) if (!_stricmp(s.choices[j].value, value)) {
            ApplyValue(i,s.choices[j].value);
            return true;
        }
    }
    return false;
}
bool RegisterMenuSetting(const char* section, const char* key, void (*apply)(const char*)) {
    if (!section || !key || !apply) return false;
    // CityMirrors is a second listener for the same Window glass choice.
    // No separate INI key. Both listeners receive the GlassReflections value.
    if (!_stricmp(section,"Graphics") && !_stricmp(key,"CityMirrors") && !cityListener) {
        cityListener = apply;
        return true;
    }
    for (int i = 0; i < count; ++i) {
        auto& s = settings[i];
        if (!_stricmp(s.section, section) && !_stricmp(s.key, key) && s.mode != Restart && !listeners[i]) {
            listeners[i] = apply;
            return true;
        }
    }
    return false;
}
} // namespace
UB_MODULE(menu, "Menu", nullptr, Ready, nullptr, nullptr);
#endif
