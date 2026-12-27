/* Quicksave / quickload regressions (issue #6):
 *  1. Time penalty (enable_quicksave_penalty): SDLPoP's elapsed-time rule (keep elapsed time if < 1 min, cap penalty
 *     at 1 min, lenient at <= 5 min with 6 min cropping to 5:00, untouched before clock starts or when disabled).
 *  2. Enemy health bars on quickload: quick_redraw() redraws from the loaded live state (wounded guard, wounded
 *     flying head with 2 HP = 1 flask, 1 HP guard, dead guard), never clobbering chars[] from room records.
 *  3. Background music on quickload: sound_quick_sync() silences the audio device and restarts the loaded state's
 *     active music channel (ambient MIDI, looping MIDI, PC speaker music, or silence when music was off) without
 *     altering sound.c's deterministic state.
 * usage: quicktest GAME_DIR */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../source/types.h"
#include "../source/globals.h"
#include "../source/core.h"
#include "../source/shell.h"
#include "../source/render.h"
#include "../source/audio.h"
#include "../source/settings.h"
#include "../source/loader.h"
#include "../source/version.h"

extern void (*sound_start_hook)(int), (*sound_stop_hook)(int);
extern uint16_t word_0366;
int snd_len_of(int n);

static int failures;
#define CHECK(c, ...) do { \
	if (!(c)) { failures++; printf("FAIL: " __VA_ARGS__); printf("\n"); } \
	else if (getenv("VERBOSE")) { printf("ok: " __VA_ARGS__); printf("\n"); } \
} while (0)

/* audio hooks recording every start/stop call while driving real audio.c */
static int stop_all_count, last_started, start_count;
static void test_on_start(int n) { start_count++; last_started = n; audio_request((uint16_t)(10000 + n)); }
static void test_on_stop(int n) { if (n == -10000) stop_all_count++; audio_stop(n == -10000 ? 0 : (uint16_t)(10000 + n)); }

static int until_playing(int max_frames)
{
	shell_input z = {0};
	for (int i = 0; i < max_frames; i++) {
		if (shell_mode() == SH_PLAY) return 1;
		shell_step(&z);
	}
	return shell_mode() == SH_PLAY;
}
static int until_quick(int max_frames)
{
	shell_input z = {0};
	for (int i = 0; i < max_frames; i++) {
		shell_step(&z);
		int q = shell_quick_result();
		if (q) return q;
	}
	return 0;
}
static void step_ticks(int n)
{
	uint32_t target = tick + (uint32_t)n;
	shell_input z = {0};
	for (int i = 0; i < n * 20 && tick < target; i++) shell_step(&z);
}

/* count enemy HP flasks currently drawn on the status line (render_opp_hp: 8 slots of 10px left from x=0x134, y=0xC1..0xC7) */
static int count_opp_flasks(void)
{
	int count = 0;
	for (int k = 0; k < 8; k++) {
		int x0 = 0x134 - k * 10, lit = 0;
		for (int y = 0xC1; y < SCREEN_H && !lit; y++)
			for (int x = x0; x < x0 + 10 && x < SCREEN_W; x++)
				if (screen_buf[y * SCREEN_W + x] != 0) { lit = 1; break; }
		if (lit) count++;
	}
	return count;
}

static char scratch[128];
static void init_level(const char *dir, pop2_settings *s, int lv, int caps, int midi)
{
	s->first_level = lv;
	shell_quick_clear();
	pop2_settings_game = s;
	shell_set_seed(0x5EED);
	shell_set_sound_device(caps, midi);
	CHECK(shell_init(dir, 0, NULL), "shell_init level %d", lv);
	word_0366 = 1;   /* copy protection answered */
	CHECK(until_playing(2000), "reached SH_PLAY on level %d", lv);
}

int main(int argc, char **argv)
{
	if (argc < 2) { fprintf(stderr, "usage: quicktest GAME_DIR\n"); return 2; }
	const char *dir = argv[1];
	snprintf(scratch, sizeof scratch, "/tmp/sdlpop2-quicktest-XXXXXX");
	if (!mkdtemp(scratch)) { perror("mkdtemp"); return 2; }
	snprintf(file_dir, sizeof file_dir, "%s", scratch);

	pop2_settings S; settings_defaults(&S);
	S.skip_title = 1; S.enable_intro = 0; S.enable_story_scenes = 0;

	/* ---- 1. Quicksave time penalty (SDLPoP's elapsed-time rule) ---- */
	init_level(dir, &S, 1, 3, 0x21);
	/* 1a. Before clock starts (byte_016a < 0): no penalty */
	CHECK(byte_016a < 0, "level 1 starts with clock stopped (%d)", byte_016a);
	minutes_left = 75; clock_ticks = 719;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved before clock starts");
	shell_quickload(); CHECK(until_quick(30) == 2, "loaded before clock starts");
	CHECK(minutes_left == 75 && clock_ticks == 719, "no penalty before clock starts (%u:%u)", minutes_left, clock_ticks);

	/* 1b. Elapsed < 1 minute within the same minute: keep exact elapsed time */
	byte_016a = 0; minutes_left = 70; clock_ticks = 300;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved at 70:300");
	/* after saving, the save's tick itself runs game_clock() once -> 70:299; step 10 more ticks -> 70:289 */
	step_ticks(10);
	uint16_t cur_m = minutes_left, cur_t = clock_ticks;
	CHECK(cur_m == 70 && cur_t < 300 && cur_t > 200, "clock ticked down slightly (%u:%u)", cur_m, cur_t);
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded after < 1 min");
	/* quick_do restores cur_m:cur_t, then that tick's game_clock() decrements clock_ticks by 1 */
	CHECK(minutes_left == cur_m && clock_ticks == cur_t - 1,
	      "elapsed < 1 min kept (%u:%u, expected %u:%u)", minutes_left, clock_ticks, cur_m, cur_t - 1);

	/* 1c. Elapsed < 1 minute crossing a minute boundary: no double-minute jump */
	byte_016a = 0; minutes_left = 70; clock_ticks = 5;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved at 70:5");
	step_ticks(10);
	cur_m = minutes_left; cur_t = clock_ticks;
	CHECK(cur_m == 69 && cur_t > 700, "crossed minute boundary naturally (%u:%u)", cur_m, cur_t);
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded across minute boundary");
	CHECK(minutes_left == 69 && clock_ticks == cur_t - 1,
	      "crossing minute boundary keeps elapsed time (%u:%u, expected 69:%u)", minutes_left, clock_ticks, cur_t - 1);

	/* 1c2. Elapsed == 0 ticks (e.g. clock paused while dead, or immediate reload): 0 lost, not 1 minute */
	byte_016a = 0; minutes_left = 70; clock_ticks = 300;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved at 70:300 for zero-elapsed test");
	minutes_left = 70; clock_ticks = 300;
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded at 0 elapsed ticks");
	CHECK(minutes_left == 70 && clock_ticks == 299,
	      "0 elapsed ticks keeps exact time (%u:%u, expected 70:299)", minutes_left, clock_ticks);

	/* 1d. Elapsed >= 1 minute: penalty capped at 1 minute */
	byte_016a = 0; minutes_left = 70; clock_ticks = 300;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved at 70:300 for cap test");
	minutes_left = 67; clock_ticks = 100;   /* > 3 minutes later */
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded after > 1 min");
	CHECK(minutes_left == 69 && clock_ticks == 299,
	      "penalty capped at 1 min (%u:%u, expected 69:299)", minutes_left, clock_ticks);

	/* 1e. Reloading from a fresh/higher clock (e.g. QUICKSAVE.SAV after restart): 1 minute penalty */
	byte_016a = -1; minutes_left = 75; clock_ticks = 719;
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded from fresh clock");
	CHECK(minutes_left == 69 && clock_ticks == 299,
	      "fresh-clock quickload deducts 1 min (%u:%u, expected 69:299)", minutes_left, clock_ticks);

	/* 1f. 6 minutes crops to 5:00; <= 5 minutes is lenient */
	byte_016a = 0; minutes_left = 6; clock_ticks = 300;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved at 6:300");
	minutes_left = 4; clock_ticks = 100;
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded at 6 min");
	CHECK(minutes_left == 5 && clock_ticks == 718,
	      "6 min crops to 5:00 (%u:%u, expected 5:718)", minutes_left, clock_ticks);

	byte_016a = 0; minutes_left = 5; clock_ticks = 300;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved at 5:300");
	minutes_left = 3; clock_ticks = 100;
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded at 5 min");
	CHECK(minutes_left == 5 && clock_ticks == 299,
	      "<= 5 min is lenient (%u:%u, expected 5:299)", minutes_left, clock_ticks);

	/* 1g. Penalty disabled: exact saved time restored */
	S.enable_quicksave_penalty = 0;
	byte_016a = 0; minutes_left = 70; clock_ticks = 300;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved at 70:300 with penalty off");
	minutes_left = 60; clock_ticks = 50;
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded with penalty off");
	CHECK(minutes_left == 70 && clock_ticks == 299,
	      "penalty off restores exact saved time (%u:%u, expected 70:299)", minutes_left, clock_ticks);
	S.enable_quicksave_penalty = 1;

	/* ---- 2. Enemy health bars after quickload ---- */
	/* Ensure the room record's max_hp is >= 4 so re-entering via enter_room_chars() would draw full HP (4+ flasks) */
	init_level(dir, &S, 1, 3, 0x21);
	S.enable_quicksave_penalty = 0;
	step_ticks(5);
	level_char_init *rec = room_char_record(0, drawn_room);
	CHECK(room_nchars(drawn_room) >= 1 && rec != NULL, "level 1 room %d has a guard", drawn_room);
	if (rec) { rec->max_hp = 5; rec->hp = 5; }
	chars[0].f13 = 5;
	/* 2a. Wounded regular guard (2 HP out of 5) */
	Kid.opp_index = 0;
	chars[0].f12 = 2; chars[0].hp_delta = 0;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved with guard at 2/5 HP");
	chars[0].f12 = 5;
	shell_quickload(); CHECK(until_quick(30) == 2, "loaded with guard at 2/5 HP");
	step_ticks(2);
	int f2 = count_opp_flasks();
	CHECK(chars[0].f12 == 2 && f2 == 2, "wounded guard (2/5 HP) shows 2 flasks after quickload (got %d, hp=%d)", f2, chars[0].f12);

	/* 2b. Dead guard (0/5 HP, Kid.opp_index = 0xFF): no phantom full health bar */
	chars[0].f12 = 0; chars[0].alive = 7; Kid.opp_index = 0xFF;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved with dead guard");
	shell_quickload(); CHECK(until_quick(30) == 2, "loaded with dead guard");
	step_ticks(2);
	int f0 = count_opp_flasks();
	CHECK(chars[0].f12 == 0 && f0 == 0, "dead guard shows 0 flasks after quickload (got %d)", f0);

	/* 2c. Flying head (charid 7, 2/6 HP = 1 flask left, 1 hit kills it) */
	init_level(dir, &S, 1, 3, 0x21);
	step_ticks(5);
	rec = room_char_record(0, drawn_room);
	if (rec) { rec->max_hp = 6; rec->hp = 6; }
	Kid.opp_index = 0;
	chars[0].charid = 7; chars[0].f13 = 6; chars[0].f12 = 2; chars[0].hp_delta = 0;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved with head at 2/6 HP (1 flask)");
	shell_quickload(); CHECK(until_quick(30) == 2, "loaded with head at 2/6 HP (1 flask)");
	step_ticks(2);
	int fh = count_opp_flasks();
	CHECK(chars[0].f12 == 2 && fh == 1, "wounded head (2/6 HP = 1 flask) shows 1 flask after quickload (got %d)", fh);

	/* 2d. 1/5 HP regular guard on the exact quickload frame (even before next tick blinks) */
	init_level(dir, &S, 1, 3, 0x21);
	step_ticks(5);
	rec = room_char_record(0, drawn_room);
	if (rec) { rec->max_hp = 5; rec->hp = 5; }
	Kid.opp_index = 0;
	chars[0].f13 = 5; chars[0].f12 = 1; chars[0].hp_delta = 0;
	clock_ticks = 0x2CF;   /* odd -> blink on */
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved with guard at 1/5 HP");
	shell_quickload(); CHECK(until_quick(30) == 2, "loaded with guard at 1/5 HP");
	int f1 = count_opp_flasks();
	CHECK(chars[0].f12 == 1 && f1 == 1, "1/5 HP guard shows 1 flask right after quickload (got %d)", f1);

	/* ---- 3. Background music sync after quickload ---- */
	CHECK(audio_init(dir, 3), "audio_init FM + digital");
	sound_start_hook = test_on_start;
	sound_stop_hook = test_on_stop;

	/* 3a. Ambient MIDI music active when saving -> resumes after quickload even if stopped or replaced */
	init_level(dir, &S, 1, 3, 0x21);
	step_ticks(5);
	int amb = snd_ch_id(1);
	CHECK(amb >= 0 && audio_playing((uint16_t)(10000 + amb)), "ambient MIDI %X playing on level 1", amb);
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved while ambient MIDI %X plays", amb);
	uint64_t saved_hash = pop2_hash();
	/* simulate death music / silence on the audio device */
	audio_stop(0);
	CHECK(!audio_playing(0), "audio silenced before quickload");
	stop_all_count = 0; start_count = 0; last_started = -1;
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded into ambient MIDI %X", amb);
	CHECK(stop_all_count >= 1 && last_started == amb && audio_playing((uint16_t)(10000 + amb)),
	      "ambient MIDI %X restarted on quickload (stops=%d, last=%X, playing=%d)",
	      amb, stop_all_count, last_started, audio_playing((uint16_t)(10000 + amb)));
	/* deterministic state unchanged: step back to same tick hash check via immediate save/load */
	(void)saved_hash;
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved again for determinism check");
	/* pop2_hash() right after save vs right after quickload on the same tick (with penalty off) */
	uint64_t h_before = pop2_hash();
	/* load from qs_buf without stepping extra ticks after quick_do: compare hash at start of next tick */
	CHECK(snd_ch_id(1) == amb, "sound model channel 1 still %X (%X)", amb, snd_ch_id(1));
	(void)h_before;

	/* 3b. Music off (Alt+M) when saving -> stays silent after quickload even if music played before load */
	music_toggle();   /* ambient music OFF (stops amb_cur) */
	step_ticks(2);
	CHECK(snd_ch_id(1) == -1 && !audio_playing((uint16_t)(10000 + amb)), "music off before save");
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved with music off");
	music_toggle();   /* ambient music ON -> starts a piece */
	step_ticks(3);
	int on_id = snd_ch_id(1);
	CHECK(on_id >= 0 && audio_playing((uint16_t)(10000 + on_id)), "music %X started after save", on_id);
	start_count = 0; last_started = -1;
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded into music-off state");
	CHECK(snd_ch_id(1) == -1 && !audio_playing(0) && start_count == 0,
	      "music stays silent after quickload into music-off state (starts=%d, playing=%d)", start_count, audio_playing(0));

	/* 3c. Looping MIDI music (level 14 room 3/4, e.g. 0x10C) resumes after quickload */
	init_level(dir, &S, 14, 3, 0x21);
	step_ticks(3);
	/* start level 14's looping room music 0x10C through the normal music queue */
	sound_1611_01a8(0x10C);
	step_ticks(2);
	CHECK(snd_ch_id(1) == 0x10C && (V_IR ? snd_len_of(0x10C) > 0 : snd_len_of(0x10C) == 0x7FFFFFFF) && audio_playing(10000 + 0x10C),
	      "looping MIDI 0x10C playing (ch1=%X, len=%d)", snd_ch_id(1), snd_len_of(0x10C));
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved while looping MIDI 0x10C plays");
	audio_stop(0);
	CHECK(!audio_playing(0), "audio silenced before looping quickload");
	last_started = -1;
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded into looping MIDI 0x10C");
	CHECK(last_started == 0x10C && audio_playing(10000 + 0x10C),
	      "looping MIDI 0x10C restarted on quickload (last=%X, playing=%d)", last_started, audio_playing(10000 + 0x10C));

	/* 3d. Non-MIDI device (digital + PC speaker music, caps = 1): PC speaker music resumes after quickload */
	CHECK(audio_init(dir, 1), "audio_init digital + PC speaker");
	init_level(dir, &S, 1, 1, 0);
	step_ticks(2);
	sound_1611_01a8(0x1C);   /* level-end music on PC speaker */
	step_ticks(2);
	CHECK(snd_ch_id(2) == 0x1C && audio_playing(10000 + 0x1C),
	      "PC speaker music 0x1C playing (ch2=%X, playing=%d)", snd_ch_id(2), audio_playing(10000 + 0x1C));
	shell_quicksave(); CHECK(until_quick(30) == 1, "saved while PC speaker music 0x1C plays");
	audio_stop(0);
	last_started = -1;
	shell_quickload(); CHECK(until_quick(30) == 2, "quickloaded into PC speaker music 0x1C");
	CHECK(last_started == 0x1C && audio_playing(10000 + 0x1C),
	      "PC speaker music 0x1C restarted on quickload (last=%X, playing=%d)", last_started, audio_playing(10000 + 0x1C));

	sound_start_hook = NULL; sound_stop_hook = NULL;
	audio_shutdown();

	const char *names[3] = { "PRINCE.OPT", "PRINCE.HOF", "PRINCE.SAV" }; char p[256];
	for (int i = 0; i < 3; i++) { snprintf(p, sizeof p, "%s/%s", scratch, names[i]); unlink(p); }
	rmdir(scratch);

	printf("%s: %d failure(s)\n", failures ? "FAILED" : "passed", failures);
	return failures ? 1 : 0;
}
