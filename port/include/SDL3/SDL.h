/*
 * MSXPi SDL3 shim
 * ---------------
 * Nao e o SDL. E uma camada minima, compativel em nivel de codigo-fonte com o
 * subconjunto do SDL3 usado pelo nucleo do openMSX, implementada sobre o
 * Circle (port/sdlshim/sdlshim.cpp):
 *   - fila de eventos (teclado/mouse USB alimentam SDL_PushEvent)
 *   - SDL_AudioStream (consumido pelo driver de som do Circle)
 *   - tempo (SDL_GetTicksNS / SDL_Delay)
 *   - superficies em memoria (SDL_Surface) para o rasterizador por software
 * Janela/GL/joystick sao stubs.
 * Os scancodes seguem a tabela HID USB (a mesma convencao do SDL), o que
 * permite repassar diretamente os codigos vindos do teclado USB.
 */
#ifndef MSXPI_SDL_SHIM_H
#define MSXPI_SDL_SHIM_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t  Uint8;
typedef int8_t   Sint8;
typedef uint16_t Uint16;
typedef int16_t  Sint16;
typedef uint32_t Uint32;
typedef int32_t  Sint32;
typedef uint64_t Uint64;
typedef int64_t  Sint64;

#define SDL_INIT_AUDIO    0x00000010u
#define SDL_INIT_VIDEO    0x00000020u
#define SDL_INIT_JOYSTICK 0x00000200u
#define SDL_INIT_EVENTS   0x00004000u

bool SDL_Init(Uint32 flags);
bool SDL_InitSubSystem(Uint32 flags);
void SDL_QuitSubSystem(Uint32 flags);
Uint32 SDL_WasInit(Uint32 flags);
void SDL_Quit(void);
const char* SDL_GetError(void);
bool SDL_SetHint(const char* name, const char* value);

#define SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES "SDL_AUDIO_DEVICE_SAMPLE_FRAMES"
#define SDL_HINT_ENABLE_SCREEN_KEYBOARD     "SDL_ENABLE_SCREEN_KEYBOARD"
#define SDL_HINT_KEYCODE_OPTIONS            "SDL_KEYCODE_OPTIONS"
#define SDL_HINT_VIDEO_DRIVER               "SDL_VIDEO_DRIVER"

/* ------------------------------------------------------------------ tempo */
Uint64 SDL_GetTicks(void);
Uint64 SDL_GetTicksNS(void);
void SDL_Delay(Uint32 ms);
void SDL_DelayNS(Uint64 ns);

/* ---------------------------------------------------------- propriedades */
typedef Uint32 SDL_PropertiesID;
SDL_PropertiesID SDL_CreateProperties(void);
void SDL_DestroyProperties(SDL_PropertiesID);
bool SDL_SetNumberProperty(SDL_PropertiesID, const char*, Sint64);
bool SDL_SetStringProperty(SDL_PropertiesID, const char*, const char*);
void* SDL_GetPointerProperty(SDL_PropertiesID, const char*, void*);
#define SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER  "flags"
#define SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER "height"
#define SDL_PROP_WINDOW_CREATE_TITLE_STRING  "title"
#define SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER  "width"
#define SDL_PROP_WINDOW_CREATE_X_NUMBER      "x"
#define SDL_PROP_WINDOW_CREATE_Y_NUMBER      "y"
#define SDL_PROP_WINDOW_WIN32_HWND_POINTER   "hwnd"

/* ------------------------------------------------------------- scancodes */
typedef enum SDL_Scancode {
	SDL_SCANCODE_UNKNOWN = 0,
	SDL_SCANCODE_A = 4, SDL_SCANCODE_B, SDL_SCANCODE_C, SDL_SCANCODE_D, SDL_SCANCODE_E,
	SDL_SCANCODE_F, SDL_SCANCODE_G, SDL_SCANCODE_H, SDL_SCANCODE_I, SDL_SCANCODE_J,
	SDL_SCANCODE_K, SDL_SCANCODE_L, SDL_SCANCODE_M, SDL_SCANCODE_N, SDL_SCANCODE_O,
	SDL_SCANCODE_P, SDL_SCANCODE_Q, SDL_SCANCODE_R, SDL_SCANCODE_S, SDL_SCANCODE_T,
	SDL_SCANCODE_U, SDL_SCANCODE_V, SDL_SCANCODE_W, SDL_SCANCODE_X, SDL_SCANCODE_Y,
	SDL_SCANCODE_Z,
	SDL_SCANCODE_1 = 30, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4, SDL_SCANCODE_5,
	SDL_SCANCODE_6, SDL_SCANCODE_7, SDL_SCANCODE_8, SDL_SCANCODE_9, SDL_SCANCODE_0,
	SDL_SCANCODE_RETURN = 40, SDL_SCANCODE_ESCAPE, SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_TAB,
	SDL_SCANCODE_SPACE, SDL_SCANCODE_MINUS, SDL_SCANCODE_EQUALS, SDL_SCANCODE_LEFTBRACKET,
	SDL_SCANCODE_RIGHTBRACKET, SDL_SCANCODE_BACKSLASH, SDL_SCANCODE_NONUSHASH,
	SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_APOSTROPHE, SDL_SCANCODE_GRAVE, SDL_SCANCODE_COMMA,
	SDL_SCANCODE_PERIOD, SDL_SCANCODE_SLASH, SDL_SCANCODE_CAPSLOCK,
	SDL_SCANCODE_F1 = 58, SDL_SCANCODE_F2, SDL_SCANCODE_F3, SDL_SCANCODE_F4, SDL_SCANCODE_F5,
	SDL_SCANCODE_F6, SDL_SCANCODE_F7, SDL_SCANCODE_F8, SDL_SCANCODE_F9, SDL_SCANCODE_F10,
	SDL_SCANCODE_F11, SDL_SCANCODE_F12,
	SDL_SCANCODE_PRINTSCREEN = 70, SDL_SCANCODE_SCROLLLOCK, SDL_SCANCODE_PAUSE,
	SDL_SCANCODE_INSERT, SDL_SCANCODE_HOME, SDL_SCANCODE_PAGEUP, SDL_SCANCODE_DELETE,
	SDL_SCANCODE_END, SDL_SCANCODE_PAGEDOWN, SDL_SCANCODE_RIGHT, SDL_SCANCODE_LEFT,
	SDL_SCANCODE_DOWN, SDL_SCANCODE_UP, SDL_SCANCODE_NUMLOCKCLEAR,
	SDL_SCANCODE_KP_DIVIDE = 84, SDL_SCANCODE_KP_MULTIPLY, SDL_SCANCODE_KP_MINUS,
	SDL_SCANCODE_KP_PLUS, SDL_SCANCODE_KP_ENTER, SDL_SCANCODE_KP_1, SDL_SCANCODE_KP_2,
	SDL_SCANCODE_KP_3, SDL_SCANCODE_KP_4, SDL_SCANCODE_KP_5, SDL_SCANCODE_KP_6,
	SDL_SCANCODE_KP_7, SDL_SCANCODE_KP_8, SDL_SCANCODE_KP_9, SDL_SCANCODE_KP_0,
	SDL_SCANCODE_KP_PERIOD,
	SDL_SCANCODE_NONUSBACKSLASH = 100, SDL_SCANCODE_APPLICATION, SDL_SCANCODE_POWER,
	SDL_SCANCODE_KP_EQUALS,
	SDL_SCANCODE_F13 = 104, SDL_SCANCODE_F14, SDL_SCANCODE_F15, SDL_SCANCODE_F16,
	SDL_SCANCODE_F17, SDL_SCANCODE_F18, SDL_SCANCODE_F19, SDL_SCANCODE_F20,
	SDL_SCANCODE_F21, SDL_SCANCODE_F22, SDL_SCANCODE_F23, SDL_SCANCODE_F24,
	SDL_SCANCODE_EXECUTE = 116, SDL_SCANCODE_HELP, SDL_SCANCODE_MENU, SDL_SCANCODE_SELECT,
	SDL_SCANCODE_STOP, SDL_SCANCODE_AGAIN, SDL_SCANCODE_UNDO, SDL_SCANCODE_CUT,
	SDL_SCANCODE_COPY, SDL_SCANCODE_PASTE, SDL_SCANCODE_FIND, SDL_SCANCODE_MUTE,
	SDL_SCANCODE_VOLUMEUP, SDL_SCANCODE_VOLUMEDOWN,
	SDL_SCANCODE_KP_COMMA = 133, SDL_SCANCODE_KP_EQUALSAS400,
	SDL_SCANCODE_INTERNATIONAL1 = 135, SDL_SCANCODE_INTERNATIONAL2, SDL_SCANCODE_INTERNATIONAL3,
	SDL_SCANCODE_INTERNATIONAL4, SDL_SCANCODE_INTERNATIONAL5, SDL_SCANCODE_INTERNATIONAL6,
	SDL_SCANCODE_INTERNATIONAL7, SDL_SCANCODE_INTERNATIONAL8, SDL_SCANCODE_INTERNATIONAL9,
	SDL_SCANCODE_LANG1 = 144, SDL_SCANCODE_LANG2, SDL_SCANCODE_LANG3, SDL_SCANCODE_LANG4,
	SDL_SCANCODE_LANG5,
	SDL_SCANCODE_LCTRL = 224, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_LALT, SDL_SCANCODE_LGUI,
	SDL_SCANCODE_RCTRL, SDL_SCANCODE_RSHIFT, SDL_SCANCODE_RALT, SDL_SCANCODE_RGUI,
	SDL_SCANCODE_MODE = 257,
	SDL_SCANCODE_MEDIA_PLAY = 262, SDL_SCANCODE_MEDIA_PAUSE, SDL_SCANCODE_MEDIA_RECORD,
	SDL_SCANCODE_MEDIA_FAST_FORWARD, SDL_SCANCODE_MEDIA_REWIND, SDL_SCANCODE_MEDIA_NEXT_TRACK,
	SDL_SCANCODE_MEDIA_PREVIOUS_TRACK, SDL_SCANCODE_MEDIA_STOP, SDL_SCANCODE_MEDIA_EJECT,
	SDL_SCANCODE_MEDIA_PLAY_PAUSE,
	SDL_SCANCODE_AC_BACK = 280,
	SDL_SCANCODE_COUNT = 512
} SDL_Scancode;

/* -------------------------------------------------------------- keycodes */
typedef Uint32 SDL_Keycode;
#define SDLK_SCANCODE_MASK (1u << 30)
#define SDL_SCANCODE_TO_KEYCODE(X) ((SDL_Keycode)(X) | SDLK_SCANCODE_MASK)

#define SDLK_UNKNOWN      0x00000000u
#define SDLK_RETURN       0x0000000du
#define SDLK_ESCAPE       0x0000001bu
#define SDLK_BACKSPACE    0x00000008u
#define SDLK_TAB          0x00000009u
#define SDLK_SPACE        0x00000020u
#define SDLK_EXCLAIM      0x00000021u
#define SDLK_DBLAPOSTROPHE 0x00000022u
#define SDLK_HASH         0x00000023u
#define SDLK_DOLLAR       0x00000024u
#define SDLK_PERCENT      0x00000025u
#define SDLK_AMPERSAND    0x00000026u
#define SDLK_APOSTROPHE   0x00000027u
#define SDLK_LEFTPAREN    0x00000028u
#define SDLK_RIGHTPAREN   0x00000029u
#define SDLK_ASTERISK     0x0000002au
#define SDLK_PLUS         0x0000002bu
#define SDLK_COMMA        0x0000002cu
#define SDLK_MINUS        0x0000002du
#define SDLK_PERIOD       0x0000002eu
#define SDLK_SLASH        0x0000002fu
#define SDLK_0 0x30u
#define SDLK_1 0x31u
#define SDLK_2 0x32u
#define SDLK_3 0x33u
#define SDLK_4 0x34u
#define SDLK_5 0x35u
#define SDLK_6 0x36u
#define SDLK_7 0x37u
#define SDLK_8 0x38u
#define SDLK_9 0x39u
#define SDLK_COLON        0x0000003au
#define SDLK_SEMICOLON    0x0000003bu
#define SDLK_LESS         0x0000003cu
#define SDLK_EQUALS       0x0000003du
#define SDLK_GREATER      0x0000003eu
#define SDLK_QUESTION     0x0000003fu
#define SDLK_AT           0x00000040u
#define SDLK_LEFTBRACKET  0x0000005bu
#define SDLK_BACKSLASH    0x0000005cu
#define SDLK_RIGHTBRACKET 0x0000005du
#define SDLK_CARET        0x0000005eu
#define SDLK_UNDERSCORE   0x0000005fu
#define SDLK_GRAVE        0x00000060u
#define SDLK_A 0x61u
#define SDLK_B 0x62u
#define SDLK_C 0x63u
#define SDLK_D 0x64u
#define SDLK_E 0x65u
#define SDLK_F 0x66u
#define SDLK_G 0x67u
#define SDLK_H 0x68u
#define SDLK_I 0x69u
#define SDLK_J 0x6au
#define SDLK_K 0x6bu
#define SDLK_L 0x6cu
#define SDLK_M 0x6du
#define SDLK_N 0x6eu
#define SDLK_O 0x6fu
#define SDLK_P 0x70u
#define SDLK_Q 0x71u
#define SDLK_R 0x72u
#define SDLK_S 0x73u
#define SDLK_T 0x74u
#define SDLK_U 0x75u
#define SDLK_V 0x76u
#define SDLK_W 0x77u
#define SDLK_X 0x78u
#define SDLK_Y 0x79u
#define SDLK_Z 0x7au
#define SDLK_DELETE       0x0000007fu
#define SDLK_CAPSLOCK     SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_CAPSLOCK)
#define SDLK_F1  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F1)
#define SDLK_F2  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F2)
#define SDLK_F3  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F3)
#define SDLK_F4  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F4)
#define SDLK_F5  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F5)
#define SDLK_F6  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F6)
#define SDLK_F7  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F7)
#define SDLK_F8  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F8)
#define SDLK_F9  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F9)
#define SDLK_F10 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F10)
#define SDLK_F11 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F11)
#define SDLK_F12 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_F12)
#define SDLK_PRINTSCREEN  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_PRINTSCREEN)
#define SDLK_SCROLLLOCK   SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_SCROLLLOCK)
#define SDLK_PAUSE        SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_PAUSE)
#define SDLK_INSERT       SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_INSERT)
#define SDLK_HOME         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_HOME)
#define SDLK_PAGEUP       SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_PAGEUP)
#define SDLK_END          SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_END)
#define SDLK_PAGEDOWN     SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_PAGEDOWN)
#define SDLK_RIGHT        SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_RIGHT)
#define SDLK_LEFT         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_LEFT)
#define SDLK_DOWN         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_DOWN)
#define SDLK_UP           SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_UP)
#define SDLK_NUMLOCKCLEAR SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_NUMLOCKCLEAR)
#define SDLK_KP_DIVIDE    SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_DIVIDE)
#define SDLK_KP_MULTIPLY  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_MULTIPLY)
#define SDLK_KP_MINUS     SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_MINUS)
#define SDLK_KP_PLUS      SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_PLUS)
#define SDLK_KP_ENTER     SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_ENTER)
#define SDLK_KP_1 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_1)
#define SDLK_KP_2 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_2)
#define SDLK_KP_3 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_3)
#define SDLK_KP_4 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_4)
#define SDLK_KP_5 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_5)
#define SDLK_KP_6 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_6)
#define SDLK_KP_7 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_7)
#define SDLK_KP_8 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_8)
#define SDLK_KP_9 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_9)
#define SDLK_KP_0 SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_0)
#define SDLK_KP_PERIOD    SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_PERIOD)
#define SDLK_KP_COMMA     SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_COMMA)
#define SDLK_KP_EQUALS    SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_KP_EQUALS)
#define SDLK_APPLICATION  SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_APPLICATION)
#define SDLK_HELP         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_HELP)
#define SDLK_MENU         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_MENU)
#define SDLK_UNDO         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_UNDO)
#define SDLK_MUTE         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_MUTE)
#define SDLK_LCTRL        SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_LCTRL)
#define SDLK_LSHIFT       SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_LSHIFT)
#define SDLK_LALT         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_LALT)
#define SDLK_LGUI         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_LGUI)
#define SDLK_RCTRL        SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_RCTRL)
#define SDLK_RSHIFT       SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_RSHIFT)
#define SDLK_RALT         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_RALT)
#define SDLK_RGUI         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_RGUI)
#define SDLK_MODE         SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_MODE)
#define SDLK_MEDIA_PLAY   SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_MEDIA_PLAY)
#define SDLK_MEDIA_STOP   SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_MEDIA_STOP)
#define SDLK_MEDIA_REWIND SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_MEDIA_REWIND)
#define SDLK_MEDIA_FAST_FORWARD   SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_MEDIA_FAST_FORWARD)
#define SDLK_MEDIA_NEXT_TRACK     SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_MEDIA_NEXT_TRACK)
#define SDLK_MEDIA_PREVIOUS_TRACK SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_MEDIA_PREVIOUS_TRACK)
#define SDLK_AC_BACK      SDL_SCANCODE_TO_KEYCODE(SDL_SCANCODE_AC_BACK)

typedef Uint16 SDL_Keymod;
#define SDL_KMOD_NONE   0x0000u
#define SDL_KMOD_LSHIFT 0x0001u
#define SDL_KMOD_RSHIFT 0x0002u
#define SDL_KMOD_LCTRL  0x0040u
#define SDL_KMOD_RCTRL  0x0080u
#define SDL_KMOD_LALT   0x0100u
#define SDL_KMOD_RALT   0x0200u
#define SDL_KMOD_LGUI   0x0400u
#define SDL_KMOD_RGUI   0x0800u
#define SDL_KMOD_NUM    0x1000u
#define SDL_KMOD_CAPS   0x2000u
#define SDL_KMOD_MODE   0x4000u
#define SDL_KMOD_SCROLL 0x8000u
#define SDL_KMOD_CTRL   (SDL_KMOD_LCTRL | SDL_KMOD_RCTRL)
#define SDL_KMOD_SHIFT  (SDL_KMOD_LSHIFT | SDL_KMOD_RSHIFT)
#define SDL_KMOD_ALT    (SDL_KMOD_LALT | SDL_KMOD_RALT)
#define SDL_KMOD_GUI    (SDL_KMOD_LGUI | SDL_KMOD_RGUI)

typedef Uint32 SDL_KeyboardID;
typedef Uint32 SDL_MouseID;
typedef Uint32 SDL_WindowID;
typedef Uint32 SDL_JoystickID;
typedef Uint32 SDL_MouseButtonFlags;

SDL_Keycode SDL_GetKeyFromScancode(SDL_Scancode scancode, SDL_Keymod mod, bool key_event);
SDL_Scancode SDL_GetScancodeFromKey(SDL_Keycode key, SDL_Keymod* mod);
const char* SDL_GetKeyName(SDL_Keycode key);
SDL_Keycode SDL_GetKeyFromName(const char* name);
const char* SDL_GetScancodeName(SDL_Scancode scancode);
SDL_Scancode SDL_GetScancodeFromName(const char* name);
SDL_Keymod SDL_GetModState(void);
bool SDL_StartTextInput(struct SDL_Window* window);
bool SDL_TextInputActive(struct SDL_Window* window);

/* ---------------------------------------------------------------- eventos */
typedef enum SDL_EventType {
	SDL_EVENT_FIRST = 0,
	SDL_EVENT_QUIT = 0x100,
	SDL_EVENT_WINDOW_SHOWN = 0x202,
	SDL_EVENT_WINDOW_HIDDEN,
	SDL_EVENT_WINDOW_EXPOSED,
	SDL_EVENT_WINDOW_MOVED,
	SDL_EVENT_WINDOW_RESIZED,
	SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED,
	SDL_EVENT_WINDOW_METAL_VIEW_RESIZED,
	SDL_EVENT_WINDOW_MINIMIZED,
	SDL_EVENT_WINDOW_MAXIMIZED,
	SDL_EVENT_WINDOW_RESTORED,
	SDL_EVENT_WINDOW_MOUSE_ENTER,
	SDL_EVENT_WINDOW_MOUSE_LEAVE,
	SDL_EVENT_WINDOW_FOCUS_GAINED,
	SDL_EVENT_WINDOW_FOCUS_LOST,
	SDL_EVENT_WINDOW_CLOSE_REQUESTED,
	SDL_EVENT_WINDOW_HIT_TEST,
	SDL_EVENT_WINDOW_ICCPROF_CHANGED,
	SDL_EVENT_WINDOW_DISPLAY_CHANGED,
	SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED,
	SDL_EVENT_WINDOW_SAFE_AREA_CHANGED,
	SDL_EVENT_WINDOW_OCCLUDED,
	SDL_EVENT_WINDOW_ENTER_FULLSCREEN,
	SDL_EVENT_WINDOW_LEAVE_FULLSCREEN,
	SDL_EVENT_WINDOW_DESTROYED,
	SDL_EVENT_WINDOW_HDR_STATE_CHANGED,
	SDL_EVENT_WINDOW_FIRST = SDL_EVENT_WINDOW_SHOWN,
	SDL_EVENT_WINDOW_LAST = SDL_EVENT_WINDOW_HDR_STATE_CHANGED,
	SDL_EVENT_KEY_DOWN = 0x300,
	SDL_EVENT_KEY_UP,
	SDL_EVENT_TEXT_EDITING,
	SDL_EVENT_TEXT_INPUT,
	SDL_EVENT_KEYMAP_CHANGED,
	SDL_EVENT_MOUSE_MOTION = 0x400,
	SDL_EVENT_MOUSE_BUTTON_DOWN,
	SDL_EVENT_MOUSE_BUTTON_UP,
	SDL_EVENT_MOUSE_WHEEL,
	SDL_EVENT_JOYSTICK_AXIS_MOTION = 0x600,
	SDL_EVENT_JOYSTICK_BALL_MOTION,
	SDL_EVENT_JOYSTICK_HAT_MOTION,
	SDL_EVENT_JOYSTICK_BUTTON_DOWN,
	SDL_EVENT_JOYSTICK_BUTTON_UP,
	SDL_EVENT_JOYSTICK_ADDED,
	SDL_EVENT_JOYSTICK_REMOVED,
	SDL_EVENT_DROP_FILE = 0x1000,
	SDL_EVENT_USER = 0x8000,
	SDL_EVENT_LAST = 0xFFFF
} SDL_EventType;

typedef struct SDL_CommonEvent { Uint32 type; Uint32 reserved; Uint64 timestamp; } SDL_CommonEvent;
typedef struct SDL_KeyboardEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp;
	SDL_WindowID windowID; SDL_KeyboardID which;
	SDL_Scancode scancode; SDL_Keycode key; SDL_Keymod mod; Uint16 raw;
	bool down; bool repeat;
} SDL_KeyboardEvent;
typedef struct SDL_TextInputEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp; SDL_WindowID windowID; const char* text;
} SDL_TextInputEvent;
typedef struct SDL_MouseMotionEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp; SDL_WindowID windowID; SDL_MouseID which;
	SDL_MouseButtonFlags state; float x, y, xrel, yrel;
} SDL_MouseMotionEvent;
typedef struct SDL_MouseButtonEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp; SDL_WindowID windowID; SDL_MouseID which;
	Uint8 button; bool down; Uint8 clicks; Uint8 padding; float x, y;
} SDL_MouseButtonEvent;
typedef enum SDL_MouseWheelDirection { SDL_MOUSEWHEEL_NORMAL, SDL_MOUSEWHEEL_FLIPPED } SDL_MouseWheelDirection;
typedef struct SDL_MouseWheelEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp; SDL_WindowID windowID; SDL_MouseID which;
	float x, y; SDL_MouseWheelDirection direction; float mouse_x, mouse_y;
	Sint32 integer_x, integer_y;
} SDL_MouseWheelEvent;
typedef struct SDL_JoyAxisEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp; SDL_JoystickID which;
	Uint8 axis; Uint8 padding1, padding2, padding3; Sint16 value; Uint16 padding4;
} SDL_JoyAxisEvent;
typedef struct SDL_JoyHatEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp; SDL_JoystickID which; Uint8 hat; Uint8 value;
} SDL_JoyHatEvent;
typedef struct SDL_JoyButtonEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp; SDL_JoystickID which; Uint8 button; bool down;
} SDL_JoyButtonEvent;
typedef struct SDL_JoyDeviceEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp; SDL_JoystickID which;
} SDL_JoyDeviceEvent;
typedef struct SDL_WindowEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp; SDL_WindowID windowID; Sint32 data1, data2;
} SDL_WindowEvent;
typedef struct SDL_DropEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp; SDL_WindowID windowID; float x, y;
	const char* source; const char* data;
} SDL_DropEvent;
typedef struct SDL_UserEvent {
	Uint32 type; Uint32 reserved; Uint64 timestamp; SDL_WindowID windowID; Sint32 code;
	void* data1; void* data2;
} SDL_UserEvent;
typedef struct SDL_QuitEvent { Uint32 type; Uint32 reserved; Uint64 timestamp; } SDL_QuitEvent;

typedef union SDL_Event {
	Uint32 type;
	SDL_CommonEvent common;
	SDL_KeyboardEvent key;
	SDL_TextInputEvent text;
	SDL_MouseMotionEvent motion;
	SDL_MouseButtonEvent button;
	SDL_MouseWheelEvent wheel;
	SDL_JoyAxisEvent jaxis;
	SDL_JoyHatEvent jhat;
	SDL_JoyButtonEvent jbutton;
	SDL_JoyDeviceEvent jdevice;
	SDL_WindowEvent window;
	SDL_DropEvent drop;
	SDL_UserEvent user;
	SDL_QuitEvent quit;
	Uint8 padding[128];
} SDL_Event;

bool SDL_PollEvent(SDL_Event* event);
bool SDL_WaitEvent(SDL_Event* event);
bool SDL_WaitEventTimeout(SDL_Event* event, Sint32 timeoutMS);
bool SDL_PushEvent(SDL_Event* event);

/* ----------------------------------------------------------------- mouse */
#define SDL_BUTTON_LEFT   1
#define SDL_BUTTON_MIDDLE 2
#define SDL_BUTTON_RIGHT  3
#define SDL_BUTTON_MASK(X) (1u << ((X) - 1))
typedef struct SDL_Cursor SDL_Cursor;
void SDL_DestroyCursor(SDL_Cursor*);
SDL_MouseButtonFlags SDL_GetMouseState(float* x, float* y);
struct SDL_Window* SDL_GetMouseFocus(void);
void SDL_WarpMouseInWindow(struct SDL_Window*, float x, float y);

/* -------------------------------------------------------------- joystick */
typedef struct SDL_Joystick SDL_Joystick;
#define SDL_HAT_CENTERED  0x00
#define SDL_HAT_UP        0x01
#define SDL_HAT_RIGHT     0x02
#define SDL_HAT_DOWN      0x04
#define SDL_HAT_LEFT      0x08
#define SDL_HAT_RIGHTUP   (SDL_HAT_RIGHT|SDL_HAT_UP)
#define SDL_HAT_RIGHTDOWN (SDL_HAT_RIGHT|SDL_HAT_DOWN)
#define SDL_HAT_LEFTUP    (SDL_HAT_LEFT|SDL_HAT_UP)
#define SDL_HAT_LEFTDOWN  (SDL_HAT_LEFT|SDL_HAT_DOWN)
SDL_Joystick* SDL_OpenJoystick(SDL_JoystickID id);
void SDL_CloseJoystick(SDL_Joystick*);
SDL_JoystickID SDL_GetJoystickID(SDL_Joystick*);
const char* SDL_GetJoystickName(SDL_Joystick*);
Sint16 SDL_GetJoystickAxis(SDL_Joystick*, int axis);
int SDL_GetNumJoystickAxes(SDL_Joystick*);
int SDL_GetNumJoystickBalls(SDL_Joystick*);
int SDL_GetNumJoystickButtons(SDL_Joystick*);
int SDL_GetNumJoystickHats(SDL_Joystick*);
void SDL_SetJoystickEventsEnabled(bool enabled);

/* ----------------------------------------------------------------- audio */
typedef enum SDL_AudioFormat {
	SDL_AUDIO_UNKNOWN = 0, SDL_AUDIO_S16 = 0x8010, SDL_AUDIO_F32 = 0x8120
} SDL_AudioFormat;
typedef Uint32 SDL_AudioDeviceID;
#define SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK ((SDL_AudioDeviceID)0xFFFFFFFFu)
typedef struct SDL_AudioSpec { SDL_AudioFormat format; int channels; int freq; } SDL_AudioSpec;
typedef struct SDL_AudioStream SDL_AudioStream;
typedef void (*SDL_AudioStreamCallback)(void* userdata, SDL_AudioStream* stream, int additional_amount, int total_amount);
SDL_AudioStream* SDL_OpenAudioDeviceStream(SDL_AudioDeviceID devid, const SDL_AudioSpec* spec,
                                           SDL_AudioStreamCallback callback, void* userdata);
bool SDL_GetAudioStreamFormat(SDL_AudioStream*, SDL_AudioSpec* src_spec, SDL_AudioSpec* dst_spec);
bool SDL_SetAudioStreamFormat(SDL_AudioStream*, const SDL_AudioSpec* src_spec, const SDL_AudioSpec* dst_spec);
bool SDL_PutAudioStreamData(SDL_AudioStream*, const void* buf, int len);
int  SDL_GetAudioStreamQueued(SDL_AudioStream*);
bool SDL_ClearAudioStream(SDL_AudioStream*);
bool SDL_PauseAudioStreamDevice(SDL_AudioStream*);
bool SDL_ResumeAudioStreamDevice(SDL_AudioStream*);
void SDL_DestroyAudioStream(SDL_AudioStream*);
bool SDL_LoadWAV(const char* path, SDL_AudioSpec* spec, Uint8** audio_buf, Uint32* audio_len);
void SDL_free(void* mem);

/* -------------------------------------------------------- superficies */
typedef enum SDL_PixelFormat {
	SDL_PIXELFORMAT_UNKNOWN = 0,
	SDL_PIXELFORMAT_RGB565 = 0x15151002u,
	SDL_PIXELFORMAT_ARGB8888 = 0x16362004u,
	SDL_PIXELFORMAT_ABGR8888 = 0x16762004u
} SDL_PixelFormat;
typedef struct SDL_Surface {
	Uint32 flags; SDL_PixelFormat format; int w, h; int pitch; void* pixels; int refcount; void* reserved;
} SDL_Surface;
SDL_Surface* SDL_CreateSurface(int w, int h, SDL_PixelFormat format);
SDL_Surface* SDL_CreateSurfaceFrom(int w, int h, SDL_PixelFormat format, void* pixels, int pitch);
void SDL_DestroySurface(SDL_Surface*);
SDL_PixelFormat SDL_GetPixelFormatForMasks(int bpp, Uint32 R, Uint32 G, Uint32 B, Uint32 A);
bool SDL_SetSurfaceColorKey(SDL_Surface*, bool enabled, Uint32 key);

/* ---------------------------------------------------- janela (stubs) */
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Texture SDL_Texture;
typedef Uint64 SDL_WindowFlags;
#define SDL_WINDOW_FULLSCREEN         0x0000000000000001ull
#define SDL_WINDOW_OPENGL             0x0000000000000002ull
#define SDL_WINDOW_RESIZABLE          0x0000000000000020ull
#define SDL_WINDOW_HIGH_PIXEL_DENSITY 0x0000000000002000ull
SDL_WindowID SDL_GetWindowID(SDL_Window*);
SDL_Window* SDL_GetWindowFromID(SDL_WindowID);
SDL_WindowFlags SDL_GetWindowFlags(SDL_Window*);
bool SDL_GetWindowSize(SDL_Window*, int* w, int* h);
bool SDL_GetWindowSizeInPixels(SDL_Window*, int* w, int* h);
bool SDL_GetWindowPosition(SDL_Window*, int* x, int* y);
bool SDL_SetWindowTitle(SDL_Window*, const char*);
bool SDL_GetWindowMouseGrab(SDL_Window*);
bool SDL_SetWindowMouseGrab(SDL_Window*, bool);
void SDL_DestroyWindow(SDL_Window*);
void SDL_DestroyRenderer(SDL_Renderer*);
void SDL_DestroyTexture(SDL_Texture*);
typedef void* SDL_GLContext;
SDL_Window* SDL_GL_GetCurrentWindow(void);

#ifdef __cplusplus
}
#endif

#endif
