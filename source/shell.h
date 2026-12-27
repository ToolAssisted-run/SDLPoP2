#pragma once
/* The program around the game's tick: start-up, the title and demo loop, the level loop (story scenes, level loads,
 * restarts, the end of a level, time out, the ending and the hall of fame), the in-game keys and menus, pause, the
 * status-line messages and the recorded demos. docs/SHELL.md has the map to the DOS program (0823:0000 on).
 *
 * The code keeps the original's structure (blocking loops that wait for keys and timers); it runs as a coroutine that
 * shell_step() resumes for one video frame (the VGA's 70.086 Hz, the frames DOSBox shows and the oracle counts).
 * The game's own clock, the 60 Hz timer (DS:24DC countdowns, the tick's DS:24DE), is derived from the frames.
 * After each step the picture is in screen_buf / render_palette (render.h).
 *
 *   shell_init(dir, argc, argv)   the game files' directory and the DOS command line words (the cheat word
 *                                 "yippeeyahoo", "LEVELn", "NOSOUNDS", "NIS", "TREE", ...)
 *   shell_step(&input)            one video frame; SHELL_EXIT once the program has quit
 *
 * Input, per frame: the keys held (the keyboard interrupt's table, by scan code), the BIOS shift flags and the
 * keystrokes typed (DOS INT 21h/06 codes: ASCII, or the scan code << 8 for Alt+letter, arrows, F keys). */
#include <stdint.h>

typedef struct shell_input {
	uint8_t down[0x60];    /* held keys by PC scan code (set 1): 0x48 up, 0x4B left, 0x4D right, 0x50 down, 0x47 Home, 0x49 PgUp,
	                          0x4F End, 0x51 PgDn, 0x1C Enter, 0x39 space, 0x2A/0x36 shifts, 0x1D ctrl, 0x38 alt, ... */
	uint8_t shift_flags;   /* 0040:0017: 1 right shift, 2 left shift, 4 ctrl, 8 alt */
	uint16_t typed[8];     /* keystrokes this frame (the BIOS queue): 0x1B Esc, 0x0D Enter, 0x09 Tab, 0x20 space, letters;
	                          0x4800 up, 0x5000 down, 0x4B00 left, 0x4D00 right, 0x4700 Home, 0x4F00 End, 0x1E00 Alt-A, ... */
	int ntyped;
} shell_input;

enum { SHELL_RUNNING = 0, SHELL_EXIT = 1 };
enum shell_mode { SH_START, SH_TITLE, SH_SCENE, SH_MENU, SH_PLAY, SH_PAUSE, SH_DEMO, SH_QUIT };

int  shell_init(const char *game_dir, int argc, const char **argv);   /* 0 when the game files are missing */
int  shell_step(const shell_input *in);   /* (the frontend clears in->ntyped after each step) */
void shell_input_key(shell_input *in, int scan, int down, int ascii);   /* a key event into the frame's input */
void shell_key_state_now(int scan, int down);   /* tests: a key pressed / released at once (from shell_tick_hook) */
void shell_key_now(int code);   /* tests: a keystroke queued at once (from shell_tick_hook: before the pass's key checks) */
void shell_input_type(shell_input *in, int code);   /* a keystroke (a DOS code) typed without holding a key */
int  shell_pc_scancode(int usb_hid);   /* SDL_Scancode (USB HID usage) -> PC scan code set 1 (0: none) */
int  shell_mode(void);            /* what the program is doing (enum shell_mode) */
int  shell_scene(void);           /* the story scene playing (0AAC:0274's number; -1 the intro 7-4-8; 0 none) */
void shell_nis_room(int level, int room, uint8_t *pixels, int rowbytes);   /* weak: 0AAC:0376 for transitions 2 / 3 */
int  shell_exit_code(void);
const char *shell_exit_message(void);   /* the text the DOS program prints when it quits (NULL: none) */
uint32_t shell_frame_count(void);
/* quick save / load (not in the DOS game; the SDL frontend's F6 / F9): a request, carried out at the start of the next
 * game tick while playing (ignored in the other modes); the core's whole state (pop2_save) in memory, one slot. After a
 * load the screen is drawn afresh from the loaded live state (the colours as they were saved) and the sound device is
 * synced to the loaded state's active music; once the clock runs, elapsed time under a minute is kept and otherwise up
 * to one minute is deducted, lenient at 5 minutes or less (SDLPoP's penalty; off with SDLPoP2.ini's
 * enable_quicksave_penalty = false). */
void shell_quicksave(void);
void shell_quickload(void);
void shell_draw_state(const void *state);   /* (tools) a savestate drawn afresh into screen_buf / render_palette, as a quickload shows it */
int  shell_quick_result(void);    /* since the last call: 1 saved, 2 loaded, -1 nothing to load, 0 none */
void shell_quick_clear(void);     /* forget the slot */
/* the slot as a file's bytes, for the frontend to keep it across runs (QUICKSAVE.SAV, as SDLPoP keeps one): the size of
 * the whole, written to `out` when `room` holds it; 0 when the slot is empty. The bytes say the release played and the
 * state's layout (pop2_state_layout), so that shell_quick_import takes back only what this program saved for this
 * release: 1 taken, 0 not (the slot is left as it was) */
size_t shell_quick_export(void *out, size_t room);
int    shell_quick_import(const void *data, size_t size);
/* the cheats (DS:10C2, 0823:0528's keys, Alt+N past level 3): on at start with the cheat word "yippeeyahoo", which
 * alone also governs the command line's LEVELn / NIS / TREE and LEVELn's hit points; the frontend turns them on or off
 * between two steps (the overlay menu's "Enable cheats"; a replay records it). Game state: quicksaves keep it. */
int  shell_cheats(void);
void shell_set_cheats(int on);
void shell_set_seed(uint32_t seed);   /* before shell_init: the random seed the program takes from the clock (DOS time()) */
/* before shell_init: the sound device the game logic knows, as the original's SETUP chose it before the program ran
 * (DS:2085: caps 1 digital, 2 MIDI; the MIDI type 0x21 FM, 0x28 MT-32, 0x29 General MIDI). It decides the sound files,
 * which sounds play on the PC speaker, the ambient music, "Music Unavailable", level 2's chime and, with no driver at
 * all, the effects waiting for the music. Default: 3, 0x21 (the CD's Sound Blaster Pro setup). A restart-only choice. */
void shell_set_sound_device(int caps, int midi_type);
/* before shell_init: the DOS release to play (version.h POP2_VER_*: -1 the game files' own, 0 1.1, 1 1.0, 2 the initial
 * release; docs/VERSIONS.md). shell_init then fails when the files are the wrong release's: shell_init_error() says why */
void shell_set_game_version(int v);
const char *shell_init_error(void);
void shell_reseed(uint32_t seed);
/* the cheats' level jump (the overlay menu's CHEATS page; a replay records it): with the cheats on while playing, to
 * level `level` at one of its entry points (shell_level_entries: the start, its checkpoints, level 7's second start) */
void shell_goto(int level, int entry);
int  shell_level_entries(int *levels, int *entries, int *rooms, int max);     /* between two steps: a new random seed (the frontend's "Restart game"; a replay records it) */

/* sounds the shell starts outside the tick's sound queue go to sound.c's hooks (sound_start_hook(res - 10000), the SDL
 * frontend's audio_request(res)): 0xFFFE the error beep (and 169B:0B9C's "press a key" blink), 10000 + 0x10C the title
 * music, 10000 + 0xFD the hall of fame's, 9999 "unable to save" */
void shell_sound(int res);        /* 194C:840E(res) / 1611:053C(res - 10000) */
void shell_sound_stop(int res);   /* 194C:83D2(res); 0: everything */
extern void (*platform_sound_volume_hook)(int v);   /* 194C:3380, 15 (sound on) or 0 (off): the frontend's audio_volume(v) */
/* the start-up (2D3E:03EE) waits, frame after frame, while this answers 1: the frontend's audio_setup_playing() (locked
 * like its other audio calls) when the MIDI device is an MT-32 or General MIDI one, whose PRESETS.DEF piece must end
 * before the title music starts it over; unset (or the FM chip): no wait */
extern int (*shell_sound_setup_hook)(void);

/* inside the shell (the coroutine): the original's waits */
void sh_frame(void);              /* one video frame passes (the 60 Hz timer runs on) */
int  sh_key(void);                /* 2768:02CA: the next keystroke, 0 when none (then one frame passes) */
int  sh_poll(void);               /* 2797:009C: the current poll routine (DS:1F32): 0D5E:0390 in the menus, else any key */
int  sh_wait(int ticks, int timer);   /* 2797:0158: a timer runs down, or a key (sh_poll) comes: the key */
int  sh_wait_key(void);           /* 2797:01A8 */
void sh_wait_timer(int timer);    /* 2797:0134 */
extern uint16_t sh_timers[4];     /* DS:24DC.. the 60 Hz countdowns (24DE = the tick's frame_delay) */
void sh_quit(int code, const char *msg);   /* 2797:000A: the program ends */
int  sh_scene(int n);             /* (also for the core's 37F0:007C, the level-8 sword scene 6) 0AAC:0274: a story scene (NIS), a transition or the copy protection; 2 when a key cut it short */
int  sh_fade(int delay, uint16_t mask, const uint8_t *target);   /* 2631:037E: the palette banks in mask to target (NULL: black); a key stops it */
void sh_set_poll(int menu);       /* DS:1F32: 0D5E:0390 (menu) or 0823:10A0 (game) */

/* the demo player (15DB): recorded inputs for the prince and the guards */
int  demo_timing_check(void);     /* 15DB:000C: -1 when the recording ended */
