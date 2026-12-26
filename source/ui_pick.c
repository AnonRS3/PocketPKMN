// ui_pick.c - choosing the Pokemon for a walk on GPU screens (v0.37): game select (mock_2_game_select),
// "Not yet compatible" (mock_2b), the game's boxes + the Pokemon's details (mock_3a), confirm, then the same
// storage step as before (storage_pick_commit = the old pickInGame A branch). Never runs during IR.
//
// Box icons: the Gen 6/7 colour icons only (source/ui_icons.c, user 2026-11-15); a "?" placeholder if one is missing.
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "storage.h"
#include "sound.h"
#include "ui.h"
#include "ui_icons.h"
#include "ui_pick.h"
#include "wbx_sprites.h"

#define MAX_GAMES       32
#define MAX_CATALOG     32
#define MAX_DIR_ENTRIES 256
#define LIST_VISIBLE    8
#define MAX_SLOTS       30

static storage_game_info games[MAX_GAMES];
static ui_title icons[MAX_GAMES];
static int ngames;

static storage_catalog_game catalog[MAX_CATALOG];
static int ncatalog;

static storage_box_mon mons[MAX_SLOTS];
static ui_image box_img[MAX_SLOTS];
static int per_box, nboxes;
static char box_name[32];

static ui_image big[2], small_cur;
static int big_species = -1, big_form = -1, big_gen = -1, big_female = -1, big_animate;

// v0.61: 3 = DS save on SD (TWiLight Menu++), 4 = SD backup file attached via extra_saves.txt
static const char *const k_kind[5] = {
	"Virtual Console", "Game card", "Game Boy Advance", "SD card (TWiLight Menu)", "SD card (backup)"
};
static const char *const k_ev[6] = { "HP", "Atk", "Def", "SpA", "SpD", "Spe" };

static void free_box(void)
{
	for (int i = 0; i < MAX_SLOTS; i++)
		ui_image_free(&box_img[i]);
}

static void free_big(void)
{
	ui_image_free(&big[0]);
	ui_image_free(&big[1]);
	ui_image_free(&small_cur);
	big_species = -1;
}

static void load_big(int species, int form, int gen, int female)
{
	if (species == big_species && form == big_form && gen == big_gen && female == big_female)
		return;
	free_big();
	static u8 spr[WBX_SPRITE_SIZE];
	// Gen 1/2 and Gen 3 sets; v0.90: Gen 5-7 forms and the female picture (Pyroar)
	wbx_sprite_load_for_g(species, (gen == 2 || gen == 3 || gen >= 5) ? form : 0, gen, female, spr);
	ui_image_from_walker(&big[0], spr + WBX_SPRITE_SMALL_SIZE, 64, 48, 0);
	ui_image_from_walker(&big[1], spr + WBX_SPRITE_SMALL_SIZE + 0x300, 64, 48, 0);
	ui_image_from_walker(&small_cur, spr, 32, 24, 0);
	big_animate = memcmp(spr + WBX_SPRITE_SMALL_SIZE, spr + WBX_SPRITE_SMALL_SIZE + 0x300, 0x300) != 0;
	big_species = species;
	big_form = form;
	big_gen = gen;
	big_female = female;
}

static int load_box(int g, int box)
{
	free_box();
	nboxes = storage_game_box(g, box, mons, MAX_SLOTS, box_name, sizeof(box_name));
	if (nboxes < 0)
		return 0;
	per_box = games[g].per_box > MAX_SLOTS ? MAX_SLOTS : games[g].per_box;
	ui_icons_begin();
	for (int i = 0; i < per_box; i++)
		if (mons[i].present && !mons[i].egg)
			ui_icon_load(&box_img[i], mons[i].species, mons[i].form, mons[i].gender == 1, games[g].gen);
	ui_icons_end();
	return 1;
}

// A slot's box icon centred on (cx, cy). User: in-app box icons are only the Gen 6/7 ones (the walker's small
// sprites are shown only on the walker views) -> a missing icon is a neutral "?" placeholder.
static void slot_icon(int i, float cx, float cy)
{
	if (box_img[i].ok)
		ui_icon_draw(&box_img[i], cx, cy);
	else
		ui_icon_placeholder(cx, cy);
}

// --- shared pieces ---------------------------------------------------------------------------------------------
static void game_icon(int g, float x, float y, float size)
{
	if (g >= 0 && g < ngames && icons[g].ok)
		ui_image_draw(&icons[g].icon, x, y, size / 48.0f);
	else
		ui_box(UI_GAMEICON, x, y, size, size);
}

static void bullet(float x, float y, const char *t)
{
	ui_rect(x, y - 2.5f, 5, 5, UI_BAND);
	ui_text(x + 9, y, t, 11, UI_TEXT, 0, 'l', 1);
}

static void main_button(float x, float y, float w, float h, const char *t)
{
	ui_box(UI_GLOSS3_SEL, x, y, w, h);
	ui_rect(x + 3, y + 4, 3, h - 8, C2D_Color32(70, 130, 62, 255));
	ui_text(x + w / 2, y + h / 2, t, 12, UI_TEXT, 0, 'c', 1);
	ui_key(x + w - 15, y + h / 2, 'A', 8);
}

// A dialog over a dimmed bottom screen (mock_2b): red or green band, centred lines, one OK-style button.
static void popup(const char *title, int red, const char *const *lines, int n, const char *sub, const char *button)
{
	ui_rect(0, 0, UI_BOT_W, UI_H, C2D_Color32(20, 36, 16, 110));
	float h = 70 + n * 16 + (sub ? 14 : 0);
	float y = (UI_H - 24 - h) / 2;
	ui_box(UI_PANEL, 30, y, 260, h);
	ui_band(30, y, 260, 22, title, 12, red);
	for (int i = 0; i < n; i++)
		ui_text(160, y + 36 + i * 16, lines[i], 11, UI_TEXT, 0, 'c', 1);
	if (sub)
		ui_text(160, y + 36 + n * 16, sub, 9.5f, UI_SUB, 0, 'c', 1);
	main_button(85, y + h - 34, 150, 26, button);
}

// --- game select -----------------------------------------------------------------------------------------------
static void draw_game_select(int sel, int not_compatible)
{
	ui_target_top();
	ui_status_bar("Present games");
	if (ngames <= 0) {
		ui_box(UI_PANEL, 20, 42, 376, 160);
		ui_band(20, 42, 376, 22, "No present games found", 12, 1);
		ui_text(208, 92, "No installed or game card save was found.", 11, UI_TEXT, 0, 'c', 1);
		ui_text(208, 122, "Press Y for Absent Games to attach an SD backup", 10, UI_SUB, 0, 'c', 1);
		ui_text(208, 138, "(Checkpoint, TWiLight Menu++, or manual .sav).", 9.5f, UI_SUB, 0, 'c', 1);
		ui_text(208, 166, "Press X to configure a custom Title ID.", 10, UI_SUB, 0, 'c', 1);

		ui_target_bottom();
		ui_box(UI_PANEL, 40, 88, 240, 52);
		ui_text(160, 108, "No games to select yet.", 11, UI_TEXT, 1, 'c', 1);
		ui_text(160, 124, "Use X (Title IDs) or Y (Absent Games).", 9.5f, UI_SUB, 0, 'c', 1);
		static const char *const l0[] = { "B Back" }, *const r0[] = { "X Title IDs", "Y Absent" };
		ui_footer(l0, 1, r0, 2);
		return;
	}
	if (sel < 0 || sel >= ngames)
		sel = 0;
	const storage_game_info *g = &games[sel];
	if (ngames > 1) {
		int prev = (sel + ngames - 1) % ngames, next = (sel + 1) % ngames;
		ui_box(UI_GAMEICON, 111, 46, 34, 34);
		game_icon(prev, 111, 46, 34);
		ui_box(UI_GAMEICON, 271, 46, 34, 34);
		game_icon(next, 271, 46, 34);
	}
	ui_box(UI_GLOSS6_SEL, 178, 32, 60, 60);
	game_icon(sel, 184, 38, 48);
	ui_band(0, 98, UI_TOP_W, 22, g->name, 12, 1);
	ui_box(UI_PANEL, 20, 127, 376, 59);
	char t[64];
	snprintf(t, sizeof(t), "Trainer: %s", g->trainer);
	bullet(30, 142, t);
	snprintf(t, sizeof(t), "ID No. %05u", g->tid);
	bullet(218, 142, t);
	bullet(30, 166, k_kind[g->kind < 0 || g->kind > 4 ? 0 : g->kind]);
	snprintf(t, sizeof(t), "Generation %d", g->gen);
	bullet(218, 166, t);
	ui_box(UI_PANEL, 20, 195, 376, 40);
	ui_text(32, 208, "Choose the game whose Pok\xC3\xA9mon goes for a walk.", 11, UI_TEXT, 0, 'l', 1);
	snprintf(t, sizeof(t), "L / R: other games (%d found)  \xC2\xB7  X: Title IDs  \xC2\xB7  Y: Absent", ngames);
	ui_text(32, 224, t, 9, UI_SUB, 0, 'l', 1);

	ui_target_bottom();
	main_button(70, 92, 276 - 70 + 4, 38, "Use this game");
	static const char *const l[] = { "B Back" }, *const r[] = { "X Title IDs", "Y Absent" };
	ui_footer(l, 1, r, 2);
	if (not_compatible) {
		char a[80];
		snprintf(a, sizeof(a), "%s has no walker", g->name);
		const char *lines[3] = { a, "routes yet, so its Pok\xC3\xA9mon", "can't go for a walk." };
		popup("Not yet compatible", 1, lines, 3, "Routes come one game at a time.", "OK");
	}
}

// --- box view ----------------------------------------------------------------------------------------------------
static void slot_pos(int i, float *cx, float *cy)
{
	*cx = 60 + (i % 6) * 40; // v0.49: centred (user: "Try removing the bar and then centering the box")
	*cy = 52 + (i / 6) * 31;
}

static void gauge(float x, float y, float w, const char *name, const char *val, float frac, u32 col)
{
	ui_text(x, y, name, 9, UI_SUB, 0, 'l', 1);
	ui_text(x + w, y, val, 9, UI_TEXT, 1, 'r', 1);
	ui_rect(x, y + 6, w, 5, C2D_Color32(222, 232, 214, 255));
	if (frac > 0)
		ui_rect(x, y + 6, w * (frac > 1 ? 1 : frac) < 3 ? 3 : w * (frac > 1 ? 1 : frac), 5, col);
}

static void draw_mon_top(int g, const storage_box_mon *m, int frame)
{
	const storage_game_info *gi = &games[g];
	char t[96];
	ui_target_top();
	snprintf(t, sizeof(t), "%s \xC2\xB7 %s", gi->name, gi->trainer);
	ui_status_bar(t);
	// left: walker views + game
	ui_box(UI_PANEL, 9, 23, 187, 210);
	// v0.51 (user: "Where's the pixel grid?"; "remove the rest and the box icon and just place the walker icon under
	// the big sprite but bring the big sprite down some"; "I'd like the game and player name to be shown still"):
	// the big walker screen, the walker icon at 2x under it (both with the LCD grid), the game line at the bottom
	ui_lcd_frame(38, 38, 128, 96);
	ui_lcd(38, 38, 64, 48, 2);
	if (m && m->present && !m->egg)
		ui_image_draw(&big[big_animate ? frame : 0], 38, 38, 2);
	ui_lcd_grid(38, 38, 64, 48, 2);
	ui_lcd_frame(70, 152, 64, 48);
	ui_lcd(70, 152, 32, 24, 2);
	if (m && m->present && !m->egg)
		ui_image_draw(&small_cur, 70, 152, 2);
	ui_lcd_grid(70, 152, 32, 24, 2);
	game_icon(g, 18, 210, 18);
	ui_text(42, 214, gi->name, 9.5f, UI_TEXT, 1, 'l', 1);
	snprintf(t, sizeof(t), "%s \xC2\xB7 ID %05u", gi->trainer, gi->tid);
	ui_text(42, 225, t, 8, UI_SUB, 0, 'l', 1);
	// right: facts
	ui_box(UI_PANEL, 204, 23, 188, 210);
	if (!m || !m->present) {
		ui_band(204, 23, 188, 21, "Empty slot", 12, 0);
		return;
	}
	if (m->egg) {
		ui_band(204, 23, 188, 21, "Egg", 12, 0);
		ui_text(298, 80, "An egg cannot go for a walk.", 10, UI_SUB, 0, 'c', 1);
		return;
	}
	snprintf(t, sizeof(t), "%s  Lv.%d", m->species_name, m->level);
	ui_band(204, 23, 188, 21, t, 12, 0);
	if (m->gender < 2)
		ui_text(384, 34, m->gender ? "\xE2\x99\x80" : "\xE2\x99\x82", 12,
		        m->gender ? C2D_Color32(240, 150, 170, 255) : C2D_Color32(130, 200, 240, 255), 1, 'r', 1);
	float x = 214, x2 = 304, w = 168;
	ui_text(x, 52, "Nickname", 8.5f, UI_SUB, 0, 'l', 0);
	ui_text(x, 61, m->nickname, 10, UI_TEXT, 1, 'l', 0);
	ui_text(x2, 52, "Dex No.", 8.5f, UI_SUB, 0, 'l', 0);
	snprintf(t, sizeof(t), "%03d", m->species);
	ui_text(x2, 61, t, 10, UI_TEXT, 1, 'l', 0);
	ui_text(x, 76, "Nature", 8.5f, UI_SUB, 0, 'l', 0);
	ui_text(x, 85, m->nature[0] ? m->nature : "-", 10, UI_TEXT, 1, 'l', 0);
	ui_text(x2, 76, "Ability", 8.5f, UI_SUB, 0, 'l', 0);
	ui_text(x2, 85, m->ability[0] ? m->ability : "-", 10, UI_TEXT, 1, 'l', 0);
	snprintf(t, sizeof(t), "%u", m->friendship);
	gauge(x, 105, w, "Friendship", t, m->friendship / 255.0f, UI_BAND);
	if (m->exp_level_span) {
		snprintf(t, sizeof(t), "%u EXP", m->exp_to_next);
		gauge(x, 127, w, "Next level", t, (float)m->exp_into_level / m->exp_level_span, C2D_Color32(66, 130, 200, 255));
	} else {
		gauge(x, 127, w, "Next level", "max", 1, C2D_Color32(66, 130, 200, 255));
	}
	if (!m->has_evs) {
		ui_text(x, 152, "No EVs in Gen 1/2 (stat experience)", 9, UI_SUB, 0, 'l', 1);
		return;
	}
	int total = 0;
	for (int i = 0; i < 6; i++)
		total += m->evs[i];
	ui_text(x, 148, "EVs", 9, UI_SUB, 0, 'l', 1);
	snprintf(t, sizeof(t), "%d / 510", total);
	ui_text(x + w, 148, t, 9, UI_TEXT, 1, 'r', 1);
	for (int i = 0; i < 6; i++) {
		float yy = 160 + i * 11;
		ui_text(x, yy, k_ev[i], 8.5f, UI_SUB, 1, 'l', 1);
		float bx = x + 26, bw = w - 48;
		ui_rect(bx, yy - 2.5f, bw, 5, C2D_Color32(222, 232, 214, 255));
		float ev_max = (gi->gen >= 3 && gi->gen <= 5) ? 255.0f : 252.0f;
		if (m->evs[i]) {
			float fw = bw * m->evs[i] / ev_max;
			if (fw < 3)
				fw = 3;
			if (fw > bw)
				fw = bw;
			ui_rect(bx, yy - 2.5f, fw, 5, UI_BAND);
		}
		snprintf(t, sizeof(t), "%d", m->evs[i]);
		ui_text(x + w, yy, t, 8.5f, UI_TEXT, 1, 'r', 1);
	}
}

static void draw_box_bottom(int g, int box, int cur)
{
	char t[80];
	ui_target_bottom();
	snprintf(t, sizeof(t), "%s \xC2\xB7 %s", games[g].name, box_name[0] ? box_name : "Box");
	if (!box_name[0])
		snprintf(t, sizeof(t), "%s \xC2\xB7 Box %d", games[g].name, box + 1);
	ui_band(60, 6, 200, 22, t, 11, 0);
	// v0.49: drawn triangles (the system font has no arrow characters: they showed as "?")
	ui_arrow(48, 17, 'l', 5, UI_BAND);
	ui_arrow(272, 17, 'r', 5, UI_BAND);
	if (cur >= 0 && cur < per_box) { // v0.51: around the whole 50 x 30 icon, drawn first so no icon is covered
		float sx, sy;
		slot_pos(cur, &sx, &sy);
		ui_box(UI_GLOSS3_SEL, sx - 26, sy - 18, 52, 36);
	}
	for (int i = 0; i < per_box; i++) {
		float cx, cy;
		slot_pos(i, &cx, &cy);
		if (!mons[i].present)
			ui_rect(cx - 1.5f, cy - 1.5f, 3, 3, C2D_Color32(150, 196, 120, 200));
		else if (mons[i].egg)
			ui_text(cx, cy, "Egg", 9, UI_SUB, 1, 'c', 1);
		else
			slot_icon(i, cx, cy);
	}
	static const char *const l[] = { "B Back" }, *const r[] = { "X Games", "A Send" };
	ui_footer(l, 1, r, 2);
}

// 1 = yes (A), 0 = no (B); the box view stays behind the dialog.
static int confirm_send(int g, int box, int cur, const storage_box_mon *m)
{
	char a[64];
	snprintf(a, sizeof(a), "Send %s (Lv.%d) for a walk?", m->nickname, m->level);
	const char *lines[3] = { a, "It moves out of the game into the", "walker slot and comes back after." };
	while (aptMainLoop()) {
		sound_input();
		u32 d = hidKeysDown();
		if (d & KEY_A)
			return 1;
		if (d & KEY_B)
			return 0;
		if (ui_begin()) {
			draw_mon_top(g, m, 0);
			draw_box_bottom(g, box, cur);
			popup("Send to walker", 0, lines, 3, "B: no", "Yes");
			ui_end();
		}
	}
	return 0;
}

static void message(int g, int box, int cur, const char *title, const char *msg)
{
	char buf[256];
	snprintf(buf, sizeof(buf), "%s", msg);
	const char *lines[6];
	int n = 0;
	for (char *s = strtok(buf, "\n"); s && n < 6; s = strtok(NULL, "\n"))
		lines[n++] = s;
	while (aptMainLoop()) {
		sound_input();
		if (hidKeysDown() & (KEY_A | KEY_B))
			return;
		if (ui_begin()) {
			draw_mon_top(g, &mons[cur], 0);
			draw_box_bottom(g, box, cur);
			popup(title, 1, lines, n, NULL, "OK");
			ui_end();
		}
	}
}

// Box view of game g. Returns 1 = moved into the walker slot, 0 = back to the game list.
static int box_view(int g)
{
	int box = 0, cur = 0, frame = 0;
	u64 flip = osGetTime();
	if (!load_box(g, box))
		return 0;
	while (aptMainLoop()) {
		sound_input();
		u32 d = hidKeysDown();
		if (d & (KEY_B | KEY_X))
			return 0;
		int rows = (per_box + 5) / 6;
		if (d & KEY_RIGHT)
			cur = (cur % 6 == 5 || cur + 1 >= per_box) ? cur - cur % 6 : cur + 1;
		if (d & KEY_LEFT)
			cur = cur % 6 == 0 ? (cur + 5 < per_box ? cur + 5 : per_box - 1) : cur - 1;
		if (d & KEY_DOWN)
			cur = (cur + 6 < per_box) ? cur + 6 : cur % 6;
		if (d & KEY_UP)
			cur = cur >= 6 ? cur - 6 : ((rows - 1) * 6 + cur < per_box ? (rows - 1) * 6 + cur : cur);
		if ((d & (KEY_R | KEY_L)) && nboxes > 0) {
			box = (box + ((d & KEY_R) ? 1 : nboxes - 1)) % nboxes;
			load_box(g, box);
		}
		if (d & KEY_TOUCH) {
			touchPosition tp;
			hidTouchRead(&tp);
			for (int i = 0; i < per_box; i++) {
				float cx, cy;
				slot_pos(i, &cx, &cy);
				if (tp.px >= cx - 18 && tp.px < cx + 18 && tp.py >= cy - 14 && tp.py < cy + 14)
					cur = i;
			}
			if (tp.py < 30 && tp.px < 60 && nboxes > 0) { // audit M13
				box = (box + nboxes - 1) % nboxes;
				load_box(g, box);
			} else if (tp.py < 30 && tp.px > 260 && nboxes > 0) {
				box = (box + 1) % nboxes;
				load_box(g, box);
			}
		}
		const storage_box_mon *m = &mons[cur];
		if (m->present && !m->egg)
			load_big(m->species, m->form, games[g].gen, m->gender == 1);
		if (d & KEY_A) {
			if (!m->present)
				message(g, box, cur, "Send to walker", "That slot is empty.");
			else if (m->egg)
				message(g, box, cur, "Send to walker", "An egg cannot go for a walk.");
			else if (confirm_send(g, box, cur, m)) {
				char msg[200] = "";
				if (storage_pick_commit(g, box, cur, msg, sizeof(msg)))
					return 1;
				message(g, box, cur, "Could not send", msg);
				load_box(g, box);
			}
		}
		if (big_animate && osGetTime() - flip >= 500) {
			frame ^= 1;
			flip = osGetTime();
		}
		if (ui_begin()) {
			draw_mon_top(g, m, frame);
			draw_box_bottom(g, box, cur);
			ui_end();
		}
	}
	return 0;
}

static void free_icons(void)
{
	for (int i = 0; i < ngames; i++)
		ui_title_free(&icons[i]);
}

static void release_all(void)
{
	free_box();
	free_big();
	free_icons();
	ngames = 0;
	if (storage_games_cached())
		storage_games_close_session();
	else
		storage_games_release();
}

static int rescan_games(char *why, int why_size)
{
	free_icons();
	ngames = 0;
	storage_games_release();
	ui_loading("Looking for your games\xE2\x80\xA6");
	ngames = storage_games_scan(games, MAX_GAMES, why, why_size);
	if (ngames > 0) {
		for (int i = 0; i < ngames; i++)
			ui_title_load(&icons[i], games[i].title_id);
	}
	return ngames;
}

// --- shared helpers for Absent Games, SD File Picker, and Custom Title IDs -------------------------------------
static void wrap_text_2(const char *src, float max_w, float size, char *l1, size_t s1, char *l2, size_t s2)
{
	l1[0] = 0;
	l2[0] = 0;
	if (!src || !src[0])
		return;
	if (ui_text_width(src, size) <= max_w) {
		snprintf(l1, s1, "%s", src);
		return;
	}
	size_t len = strlen(src);
	size_t cut = 0;
	for (size_t i = 0; i < len; i++) {
		char tmp[280];
		size_t n = i + 1 < sizeof(tmp) ? i + 1 : sizeof(tmp) - 1;
		memcpy(tmp, src, n);
		tmp[n] = 0;
		if (ui_text_width(tmp, size) > max_w)
			break;
		if (src[i] == '/' || src[i] == ' ')
			cut = i + 1;
		else if (cut == 0 && i > 0)
			cut = i;
	}
	if (cut == 0 || cut >= len)
		cut = len / 2;
	if (cut >= s1)
		cut = s1 - 1;
	memcpy(l1, src, cut);
	l1[cut] = 0;
	const char *rest = src + cut;
	if (ui_text_width(rest, size) <= max_w) {
		snprintf(l2, s2, "%s", rest);
	} else {
		// Show the tail of the second line with an ellipsis so the filename stays visible.
		size_t rlen = strlen(rest);
		size_t start = 0;
		char buf[160];
		while (start < rlen) {
			snprintf(buf, sizeof(buf), "\xE2\x80\xA6%.150s", rest + start);
			if (ui_text_width(buf, size) <= max_w)
				break;
			start++;
		}
		snprintf(l2, s2, "%.159s", buf);
	}
}

static void draw_list_frame(const char *header, int count, int sel, int scroll,
                            void (*draw_row)(int idx, float y, int selected))
{
	ui_target_bottom();
	ui_band(8, 4, 304, 22, header, 11, 0);
	ui_box(UI_PANEL, 8, 30, 304, 180);
	if (scroll > 0)
		ui_arrow(302, 39, 'u', 4, UI_BAND);
	if (scroll + LIST_VISIBLE < count)
		ui_arrow(302, 200, 'd', 4, UI_BAND);
	for (int r = 0; r < LIST_VISIBLE && scroll + r < count; r++) {
		int idx = scroll + r;
		float y = 36 + r * 21;
		if (idx == sel) {
			ui_rect(12, y, 282, 19, C2D_Color32(210, 232, 194, 255));
			ui_rect(12, y + 2, 3, 15, UI_BAND);
		}
		draw_row(idx, y + 9.5f, idx == sel);
	}
}

static int list_touch_hit(int count, int scroll, int *sel)
{
	touchPosition tp;
	hidTouchRead(&tp);
	if (tp.px < 12 || tp.px >= 294 || tp.py < 36 || tp.py >= 36 + LIST_VISIBLE * 21)
		return 0;
	int r = (tp.py - 36) / 21;
	int idx = scroll + r;
	if (idx < 0 || idx >= count)
		return 0;
	if (idx == *sel)
		return 1; // tap selected row again = activate (KEY_A)
	*sel = idx;
	return 0;
}

static void keep_in_view(int sel, int count, int *scroll)
{
	if (sel < *scroll)
		*scroll = sel;
	if (sel >= *scroll + LIST_VISIBLE)
		*scroll = sel - LIST_VISIBLE + 1;
	int max_scroll = count > LIST_VISIBLE ? count - LIST_VISIBLE : 0;
	if (*scroll > max_scroll)
		*scroll = max_scroll;
	if (*scroll < 0)
		*scroll = 0;
}

static void simple_message_modal(void (*draw_top)(void), const char *title, int red, const char *msg)
{
	char buf[280];
	snprintf(buf, sizeof(buf), "%s", msg ? msg : "");
	const char *lines[6];
	int n = 0;
	for (char *s = strtok(buf, "\n"); s && n < 6; s = strtok(NULL, "\n"))
		lines[n++] = s;
	if (!n)
		lines[n++] = "";
	while (aptMainLoop()) {
		sound_input();
		if (hidKeysDown() & (KEY_A | KEY_B))
			return;
		if (ui_begin()) {
			draw_top();
			ui_target_bottom();
			popup(title, red, lines, n, NULL, "OK");
			ui_end();
		}
	}
}

static int confirm_modal(void (*draw_top)(void), const char *title, int red,
                         const char *const *lines, int n, const char *sub, const char *yes_label)
{
	while (aptMainLoop()) {
		sound_input();
		u32 d = hidKeysDown();
		if (d & KEY_A)
			return 1;
		if (d & KEY_B)
			return 0;
		if (ui_begin()) {
			draw_top();
			ui_target_bottom();
			popup(title, red, lines, n, sub, yes_label);
			ui_end();
		}
	}
	return 0;
}

// --- SD File Picker (sdmc:/) -----------------------------------------------------------------------------------
typedef struct sd_entry {
	char name[256];
	int is_dir;
	unsigned long size;
} sd_entry;

static sd_entry sd_entries[MAX_DIR_ENTRIES];
static int sd_count;
static char sd_cur_dir[260];
static const storage_catalog_game *sd_target;
static int sd_sel, sd_scroll, sd_show_all;

static int is_save_filename(const char *name)
{
	if (!strcasecmp(name, "main") || !strcasecmp(name, "sav.dat"))
		return 1;
	size_t len = strlen(name);
	if (len >= 4 && !strcasecmp(name + len - 4, ".sav"))
		return 1;
	return 0;
}

static int cmp_sd_entry(const void *a, const void *b)
{
	const sd_entry *ea = (const sd_entry *)a;
	const sd_entry *eb = (const sd_entry *)b;
	if (ea->is_dir != eb->is_dir)
		return eb->is_dir - ea->is_dir;
	if (!strcmp(ea->name, ".."))
		return -1;
	if (!strcmp(eb->name, ".."))
		return 1;
	return strcasecmp(ea->name, eb->name);
}

static int sd_join(const char *dir, const char *name, char *out, size_t n)
{
	size_t dl = strlen(dir);
	int need;
	if (dl > 0 && dir[dl - 1] == '/')
		need = snprintf(out, n, "%s%s", dir, name);
	else
		need = snprintf(out, n, "%s/%s", dir, name);
	return need >= 0 && (size_t)need < n;
}

static void sd_parent(const char *dir, char *out, size_t n)
{
	snprintf(out, n, "%s", dir);
	size_t len = strlen(out);
	while (len > 6 && out[len - 1] == '/')
		out[--len] = 0;
	char *sl = strrchr(out, '/');
	if (!sl || sl < out + 5) {
		snprintf(out, n, "sdmc:/");
		return;
	}
	if (sl == out + 5)
		sl[1] = 0;
	else
		*sl = 0;
}

static int sd_load_dir(const char *dir)
{
	DIR *d = opendir(dir);
	if (!d)
		return 0;
	snprintf(sd_cur_dir, sizeof(sd_cur_dir), "%s", dir);
	sd_count = 0;
	if (strcmp(dir, "sdmc:/") != 0 && sd_count < MAX_DIR_ENTRIES) {
		snprintf(sd_entries[sd_count].name, sizeof(sd_entries[sd_count].name), "..");
		sd_entries[sd_count].is_dir = 1;
		sd_entries[sd_count].size = 0;
		sd_count++;
	}
	struct dirent *e;
	while ((e = readdir(d)) != NULL && sd_count < MAX_DIR_ENTRIES) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		char full[520];
		if (!sd_join(dir, e->d_name, full, sizeof(full)))
			continue;
		struct stat st;
		int is_dir = (e->d_type == DT_DIR);
		unsigned long sz = 0;
		if (stat(full, &st) == 0) {
			is_dir = S_ISDIR(st.st_mode);
			sz = (unsigned long)st.st_size;
		}
		if (!is_dir && !sd_show_all && !is_save_filename(e->d_name))
			continue;
		if (strlen(e->d_name) >= sizeof(sd_entries[sd_count].name))
			continue;
		memcpy(sd_entries[sd_count].name, e->d_name, strlen(e->d_name) + 1);
		sd_entries[sd_count].is_dir = is_dir;
		sd_entries[sd_count].size = sz;
		sd_count++;
	}
	closedir(d);
	if (sd_count > 1)
		qsort(sd_entries, (size_t)sd_count, sizeof(sd_entry), cmp_sd_entry);
	sd_sel = 0;
	sd_scroll = 0;
	return 1;
}

static void draw_sd_top(void)
{
	ui_target_top();
	ui_status_bar("Pick save file");
	ui_band(0, 22, UI_TOP_W, 22, sd_target ? sd_target->name : "Select save", 12, 1);
	ui_box(UI_PANEL, 16, 52, 368, 72);
	ui_text(26, 66, "Folder:", 9, UI_SUB, 0, 'l', 1);
	char l1[160], l2[160];
	wrap_text_2(sd_cur_dir, 346, 9.5f, l1, sizeof(l1), l2, sizeof(l2));
	ui_text(26, 82, l1, 9.5f, UI_TEXT, 1, 'l', 1);
	if (l2[0])
		ui_text(26, 96, l2, 9.5f, UI_TEXT, 1, 'l', 1);
	if (sd_count > 0 && sd_sel >= 0 && sd_sel < sd_count) {
		const sd_entry *e = &sd_entries[sd_sel];
		char info[160];
		if (e->is_dir)
			snprintf(info, sizeof(info), "Folder: %s", e->name);
		else
			snprintf(info, sizeof(info), "File: %s (%lu bytes)", e->name, e->size);
		ui_text(26, 113, info, 8.5f, UI_SUB, 0, 'l', 1);
	}
	ui_box(UI_PANEL, 16, 134, 368, 92);
	ui_text(26, 149, "Common save backup locations:", 9.5f, UI_TEXT, 1, 'l', 1);
	ui_text(26, 166, "\xE2\x80\xA2 /3ds/Checkpoint/saves/<game>/<backup>/main", 8.5f, UI_SUB, 0, 'l', 1);
	ui_text(26, 181, "\xE2\x80\xA2 /roms/nds/saves/<game>.sav (TWiLight Menu++)", 8.5f, UI_SUB, 0, 'l', 1);
	ui_text(26, 196, "\xE2\x80\xA2 /gm9/out/*.sav or manual SD .sav / sav.dat", 8.5f, UI_SUB, 0, 'l', 1);
	ui_text(26, 213, sd_show_all ? "Filter: showing all files (Y: .sav/main only)"
	                             : "Filter: folders + .sav / main / sav.dat (Y: all)",
	        8.5f, UI_BAND, 0, 'l', 1);
}

static void draw_sd_row(int idx, float y, int selected)
{
	const sd_entry *e = &sd_entries[idx];
	char name[260];
	if (e->is_dir)
		snprintf(name, sizeof(name), "%s/", e->name);
	else
		snprintf(name, sizeof(name), "%s", e->name);
	u32 col = e->is_dir ? UI_BAND : (is_save_filename(e->name) ? UI_TEXT : UI_SUB);
	// Truncate visually if long
	while (strlen(name) > 4 && ui_text_width(name, 9.5f) > 220)
		name[strlen(name) - 1] = 0;
	ui_text(20, y, name, 9.5f, col, selected || e->is_dir || is_save_filename(e->name), 'l', 1);
	if (!e->is_dir) {
		char sz[24];
		snprintf(sz, sizeof(sz), "%luK", (e->size + 1023) / 1024);
		ui_text(290, y, sz, 8, UI_SUB, 0, 'r', 1);
	}
}

// Returns 1 if a valid save was attached, 0 if cancelled.
static int sd_file_picker(const storage_catalog_game *cg)
{
	sd_target = cg;
	sd_show_all = 0;
	char start_dir[260] = "sdmc:/";
	if (cg->extra_path[0]) {
		sd_parent(cg->extra_path, start_dir, sizeof(start_dir));
	}
	if (!sd_load_dir(start_dir) && !sd_load_dir("sdmc:/")) {
		simple_message_modal(draw_sd_top, "SD card error", 1, "Could not open sdmc:/");
		return 0;
	}
	while (aptMainLoop()) {
		sound_input();
		u32 d = hidKeysDown();
		if (d & KEY_X)
			return 0;
		if (d & KEY_B) {
			if (strcmp(sd_cur_dir, "sdmc:/") == 0)
				return 0;
			char parent[260];
			sd_parent(sd_cur_dir, parent, sizeof(parent));
			sd_load_dir(parent);
			continue;
		}
		if (d & KEY_Y) {
			sd_show_all = !sd_show_all;
			sd_load_dir(sd_cur_dir);
			continue;
		}
		if (sd_count > 0) {
			if (d & KEY_DOWN)
				sd_sel = (sd_sel + 1) % sd_count;
			if (d & KEY_UP)
				sd_sel = (sd_sel + sd_count - 1) % sd_count;
			if (d & KEY_R)
				sd_sel = sd_sel + LIST_VISIBLE < sd_count ? sd_sel + LIST_VISIBLE : sd_count - 1;
			if (d & KEY_L)
				sd_sel = sd_sel - LIST_VISIBLE >= 0 ? sd_sel - LIST_VISIBLE : 0;
			keep_in_view(sd_sel, sd_count, &sd_scroll);
		}
		if (d & KEY_TOUCH) {
			if (list_touch_hit(sd_count, sd_scroll, &sd_sel))
				d |= KEY_A;
		}
		if ((d & KEY_A) && sd_count > 0) {
			const sd_entry *e = &sd_entries[sd_sel];
			if (e->is_dir) {
				char next[260];
				if (!strcmp(e->name, "..")) {
					sd_parent(sd_cur_dir, next, sizeof(next));
					sd_load_dir(next);
				} else if (sd_join(sd_cur_dir, e->name, next, sizeof(next))) {
					sd_load_dir(next);
				} else {
					simple_message_modal(draw_sd_top, "Folder path too long", 1, "Path exceeds 259 characters.");
				}
			} else {
				char full[260], msg[200] = "";
				if (!sd_join(sd_cur_dir, e->name, full, sizeof(full))) {
					simple_message_modal(draw_sd_top, "File path too long", 1, "Path exceeds 259 characters.");
				} else if (storage_extra_save_set(cg->code, full, msg, sizeof(msg))) {
					char ok_msg[240];
					snprintf(ok_msg, sizeof(ok_msg), "Attached to %s.\nSaved to extra_saves.txt.", cg->name);
					simple_message_modal(draw_sd_top, "Backup attached", 0, ok_msg);
					return 1;
				} else {
					simple_message_modal(draw_sd_top, "Could not attach", 1, msg);
				}
			}
		}
		if (ui_begin()) {
			draw_sd_top();
			char hdr[48];
			snprintf(hdr, sizeof(hdr), "SD card (%d item%s)", sd_count, sd_count == 1 ? "" : "s");
			draw_list_frame(hdr, sd_count, sd_sel, sd_scroll, draw_sd_row);
			if (sd_count == 0)
				ui_text(160, 118, sd_show_all ? "Empty folder." : "No .sav / main here (Y: all).", 9.5f, UI_SUB, 0, 'c', 1);
			static const char *const l[] = { "B Back" };
			static const char *const r[] = { "Y Filter", "X Close", "A Open" };
			ui_footer(l, 1, r, 3);
			ui_end();
		}
	}
	return 0;
}

// --- Custom Title IDs menu (X button) --------------------------------------------------------------------------
static int tid_indices[MAX_CATALOG];
static int tid_count, tid_sel, tid_scroll;

static int parse_hex_tid(const char *raw, u64 *out)
{
	while (*raw && isspace((unsigned char)*raw))
		raw++;
	if (raw[0] == '0' && (raw[1] == 'x' || raw[1] == 'X'))
		raw += 2;
	int digits = 0;
	u64 val = 0;
	while (*raw && !isspace((unsigned char)*raw)) {
		char c = *raw++;
		int v;
		if (c >= '0' && c <= '9')
			v = c - '0';
		else if (c >= 'a' && c <= 'f')
			v = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F')
			v = c - 'A' + 10;
		else
			return 0;
		if (++digits > 16)
			return 0;
		val = (val << 4) | (u64)v;
	}
	while (*raw && isspace((unsigned char)*raw))
		raw++;
	if (*raw != 0 || digits == 0)
		return 0;
	*out = val;
	return 1;
}

static void draw_tid_top(void)
{
	ui_target_top();
	ui_status_bar("Custom Title IDs");
	if (tid_count <= 0)
		return;
	const storage_catalog_game *cg = &catalog[tid_indices[tid_sel]];
	ui_band(0, 22, UI_TOP_W, 22, cg->name, 12, 1);
	ui_box(UI_PANEL, 18, 54, 364, 118);
	char t[80];
	snprintf(t, sizeof(t), "Generation %d", cg->gen);
	bullet(30, 72, t);
	const char *mode_txt = cg->mode == 0 ? "Probe: /sav.dat (GB VC)"
	                     : cg->mode == 1 ? "Probe: /main (3DS)"
	                                     : "Probe: GBA VC (PxiFS0)";
	bullet(186, 72, mode_txt);
	if (cg->default_tid)
		snprintf(t, sizeof(t), "Default TID: %016llX", cg->default_tid);
	else
		snprintf(t, sizeof(t), "Default TID: None (GBA inject)");
	ui_text(30, 102, t, 10, UI_SUB, 0, 'l', 1);
	if (cg->custom_tid)
		snprintf(t, sizeof(t), "Custom TID:  %016llX", cg->custom_tid);
	else
		snprintf(t, sizeof(t), "Custom TID:  Not set");
	ui_text(30, 124, t, 10.5f, cg->custom_tid ? UI_BAND : UI_TEXT, 1, 'l', 1);
	ui_text(30, 152, "Saved in title_ids.txt.", 9, UI_SUB, 0, 'l', 1);

	ui_box(UI_PANEL, 18, 182, 364, 48);
	ui_text(30, 198, "Use custom Title IDs for ROM hacks, non-standard", 9.5f, UI_TEXT, 0, 'l', 1);
	ui_text(30, 214, "region installs, or specific GBA VC injects.", 9.5f, UI_SUB, 0, 'l', 1);
}

static void draw_tid_row(int idx, float y, int selected)
{
	const storage_catalog_game *cg = &catalog[tid_indices[idx]];
	ui_text(20, y, cg->name, 10, UI_TEXT, selected, 'l', 1);
	if (cg->custom_tid) {
		char tag[24];
		snprintf(tag, sizeof(tag), "%06llX", cg->custom_tid & 0xFFFFFFULL);
		ui_text(290, y, tag, 9, UI_BAND, 1, 'r', 1);
	} else {
		ui_text(290, y, "Default", 8.5f, UI_SUB, 0, 'r', 1);
	}
}

static int title_ids_menu(void)
{
	ncatalog = storage_catalog_list(catalog, MAX_CATALOG);
	tid_count = 0;
	for (int i = 0; i < ncatalog; i++)
		if (catalog[i].supports_custom_tid)
			tid_indices[tid_count++] = i;
	if (tid_count == 0)
		return 0;
	tid_sel = 0;
	tid_scroll = 0;
	int changed = 0;
	while (aptMainLoop()) {
		sound_input();
		u32 d = hidKeysDown();
		if (d & KEY_B)
			break;
		if (d & KEY_DOWN)
			tid_sel = (tid_sel + 1) % tid_count;
		if (d & KEY_UP)
			tid_sel = (tid_sel + tid_count - 1) % tid_count;
		if (d & KEY_R)
			tid_sel = tid_sel + LIST_VISIBLE < tid_count ? tid_sel + LIST_VISIBLE : tid_count - 1;
		if (d & KEY_L)
			tid_sel = tid_sel - LIST_VISIBLE >= 0 ? tid_sel - LIST_VISIBLE : 0;
		keep_in_view(tid_sel, tid_count, &tid_scroll);
		if (d & KEY_TOUCH) {
			if (list_touch_hit(tid_count, tid_scroll, &tid_sel))
				d |= KEY_A;
		}
		const storage_catalog_game *cg = &catalog[tid_indices[tid_sel]];
		if ((d & KEY_X) && cg->custom_tid) {
			char msg[128] = "";
			if (storage_custom_tid_set(cg->code, 0, msg, sizeof(msg))) {
				ncatalog = storage_catalog_list(catalog, MAX_CATALOG);
				changed = 1;
			} else {
				simple_message_modal(draw_tid_top, "Error", 1, msg);
			}
		}
		if (d & KEY_A) {
			char init[24] = "";
			if (cg->custom_tid)
				snprintf(init, sizeof(init), "%016llX", cg->custom_tid);
			else if (cg->default_tid)
				snprintf(init, sizeof(init), "%016llX", cg->default_tid);
			SwkbdState kb;
			char buf[32] = "";
			swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, 18);
			swkbdSetHintText(&kb, "16-char hex Title ID");
			if (init[0])
				swkbdSetInitialText(&kb, init);
			swkbdSetValidation(&kb, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
			if (swkbdInputText(&kb, buf, sizeof(buf)) == SWKBD_BUTTON_CONFIRM) {
				unsigned long long val = 0;
				char msg[128] = "";
				if (!parse_hex_tid(buf, &val)) {
					simple_message_modal(draw_tid_top, "Invalid Title ID", 1,
					                     "Enter 1 to 16 hex digits\n(0-9, A-F). Example:\n0004000000055D00");
				} else if (storage_custom_tid_set(cg->code, val, msg, sizeof(msg))) {
					ncatalog = storage_catalog_list(catalog, MAX_CATALOG);
					changed = 1;
				} else {
					simple_message_modal(draw_tid_top, "Could not save", 1, msg);
				}
			}
		}
		if (ui_begin()) {
			draw_tid_top();
			draw_list_frame("Gen 1-3 & 6-7 Title IDs", tid_count, tid_sel, tid_scroll, draw_tid_row);
			static const char *const l[] = { "B Back" };
			static const char *const r_set[] = { "X Clear", "A Edit" };
			static const char *const r_def[] = { "A Edit" };
			if (cg->custom_tid)
				ui_footer(l, 1, r_set, 2);
			else
				ui_footer(l, 1, r_def, 1);
			ui_end();
		}
	}
	return changed;
}

// --- Absent Games view (Y toggle) ------------------------------------------------------------------------------
static int abs_sel, abs_scroll;

static void draw_absent_top(void)
{
	ui_target_top();
	ui_status_bar("Absent games");
	if (ncatalog <= 0)
		return;
	const storage_catalog_game *cg = &catalog[abs_sel];
	ui_band(0, 22, UI_TOP_W, 22, cg->name, 12, 0);
	ui_box(UI_PANEL, 18, 54, 364, 122);
	char t[96];
	snprintf(t, sizeof(t), "Generation %d", cg->gen);
	bullet(30, 72, t);
	const char *status = cg->extra_path[0] ? "Status: SD backup attached"
	                   : cg->is_present    ? "Status: Present"
	                                       : "Status: Absent";
	bullet(176, 72, status);
	if (cg->extra_path[0]) {
		ui_text(30, 98, "Attached SD save:", 9, UI_SUB, 0, 'l', 1);
		char l1[160], l2[160];
		wrap_text_2(cg->extra_path, 336, 9, l1, sizeof(l1), l2, sizeof(l2));
		ui_text(30, 114, l1, 9, UI_TEXT, 1, 'l', 1);
		if (l2[0])
			ui_text(30, 128, l2, 9, UI_TEXT, 1, 'l', 1);
	} else {
		ui_text(30, 108, "No SD backup path attached.", 10, UI_SUB, 0, 'l', 1);
		ui_text(30, 124, "Press A to browse sdmc:/ for a save file.", 9, UI_SUB, 0, 'l', 1);
	}
	if (cg->custom_tid) {
		snprintf(t, sizeof(t), "Custom TID: %016llX", cg->custom_tid);
		ui_text(30, 156, t, 8.5f, UI_BAND, 0, 'l', 1);
	}
	ui_box(UI_PANEL, 18, 186, 364, 44);
	ui_text(30, 200, "Attach Checkpoint, TWiLight Menu++, or manual", 9.5f, UI_TEXT, 0, 'l', 1);
	ui_text(30, 216, ".sav / main / sav.dat backups (saved in extra_saves.txt).", 8.5f, UI_SUB, 0, 'l', 1);
}

static void draw_absent_row(int idx, float y, int selected)
{
	const storage_catalog_game *cg = &catalog[idx];
	ui_text(20, y, cg->name, 10, UI_TEXT, selected, 'l', 1);
	if (cg->extra_path[0])
		ui_text(290, y, "SD backup", 8.5f, UI_BAND, 1, 'r', 1);
	else if (cg->is_present)
		ui_text(290, y, "Present", 8.5f, UI_SUB, 0, 'r', 1);
	else
		ui_text(290, y, "Absent", 8.5f, C2D_Color32(160, 160, 150, 255), 0, 'r', 1);
}

int ui_pick_for_walk(char *why, int why_size)
{
	why[0] = 0;
	if (!storage_games_cached())
		ui_loading("Looking for your games\xE2\x80\xA6"); // v0.43: the scan reads every save - show something first
	ngames = storage_games_scan(games, MAX_GAMES, why, why_size);
	if (ngames < 0) {
		release_all();
		storage_games_release();
		return -1;
	}
	for (int i = 0; i < ngames; i++)
		ui_title_load(&icons[i], games[i].title_id);
	int sel = 0, nc = 0, view_absent = 0, dirty = 0;
	while (aptMainLoop()) {
		sound_input();
		u32 d = hidKeysDown();
		if (view_absent) {
			if (d & (KEY_B | KEY_Y)) {
				view_absent = 0;
				if (dirty) {
					if (rescan_games(why, why_size) < 0) {
						release_all();
						return -1;
					}
					if (sel >= ngames)
						sel = ngames > 0 ? ngames - 1 : 0;
					dirty = 0;
				}
				continue;
			}
			if (ncatalog > 0) {
				if (d & KEY_DOWN)
					abs_sel = (abs_sel + 1) % ncatalog;
				if (d & KEY_UP)
					abs_sel = (abs_sel + ncatalog - 1) % ncatalog;
				if (d & KEY_R)
					abs_sel = abs_sel + LIST_VISIBLE < ncatalog ? abs_sel + LIST_VISIBLE : ncatalog - 1;
				if (d & KEY_L)
					abs_sel = abs_sel - LIST_VISIBLE >= 0 ? abs_sel - LIST_VISIBLE : 0;
				keep_in_view(abs_sel, ncatalog, &abs_scroll);
				if (d & KEY_TOUCH) {
					if (list_touch_hit(ncatalog, abs_scroll, &abs_sel))
						d |= KEY_A;
				}
				const storage_catalog_game *cg = &catalog[abs_sel];
				if ((d & KEY_X) && cg->extra_path[0]) {
					char line1[80];
					snprintf(line1, sizeof(line1), "Remove SD backup for %s?", cg->name);
					const char *lines[2] = { line1, "(The save file itself is NOT deleted.)" };
					if (confirm_modal(draw_absent_top, "Remove backup", 1, lines, 2, "B: cancel", "Remove")) {
						if (storage_extra_save_remove(cg->code)) {
							ncatalog = storage_catalog_list(catalog, MAX_CATALOG);
							dirty = 1;
						}
					}
				} else if (d & KEY_A) {
					if (sd_file_picker(cg)) {
						ncatalog = storage_catalog_list(catalog, MAX_CATALOG);
						dirty = 1;
					}
				}
			}
			if (ui_begin()) {
				draw_absent_top();
				draw_list_frame("Absent Games (Gen 1-7)", ncatalog, abs_sel, abs_scroll, draw_absent_row);
				static const char *const l[] = { "B Back" };
				static const char *const r_rm[] = { "Y Present", "X Remove", "A Pick" };
				static const char *const r_add[] = { "Y Present", "A Attach" };
				if (ncatalog > 0 && catalog[abs_sel].extra_path[0])
					ui_footer(l, 1, r_rm, 3);
				else
					ui_footer(l, 1, r_add, 2);
				ui_end();
			}
			continue;
		}
		if (nc) { // the Not yet compatible dialog is open
			if (d & (KEY_A | KEY_B))
				nc = 0;
		} else {
			if (d & KEY_B)
				break;
			if (d & KEY_Y) {
				ncatalog = storage_catalog_list(catalog, MAX_CATALOG);
				if (abs_sel >= ncatalog)
					abs_sel = 0;
				keep_in_view(abs_sel, ncatalog, &abs_scroll);
				view_absent = 1;
				continue;
			}
			if (d & KEY_X) {
				if (title_ids_menu()) {
					if (rescan_games(why, why_size) < 0) {
						release_all();
						return -1;
					}
					if (sel >= ngames)
						sel = ngames > 0 ? ngames - 1 : 0;
				}
				continue;
			}
			if (ngames > 0) {
				if (d & (KEY_R | KEY_RIGHT))
					sel = (sel + 1) % ngames;
				if (d & (KEY_L | KEY_LEFT))
					sel = (sel + ngames - 1) % ngames;
				if (d & KEY_TOUCH) {
					touchPosition tp;
					hidTouchRead(&tp);
					if (tp.px >= 70 && tp.px < 350 && tp.py >= 92 && tp.py < 130)
						d |= KEY_A;
				}
				if (d & KEY_A) {
					if (!games[sel].has_routes)
						nc = 1;
					else if (box_view(sel)) {
						release_all();
						return 1;
					}
				}
			}
		}
		if (ui_begin()) {
			draw_game_select(sel, nc);
			ui_end();
		}
	}
	release_all();
	return 0;
}

// --- v0.43: the walker slot holds a Pokemon back from a walk (was a text screen) -----------------------------------
static void draw_waiting(const ui_image *big, const char *label, const char *const *lines, int n, const char *title,
                         int footer_choice)
{
	ui_target_top();
	ui_status_bar("Send to walker");
	ui_lcd_frame(138, 34, 128, 96);
	ui_lcd(138, 34, 64, 48, 2);
	if (big && big->ok)
		ui_image_draw(big, 138, 34, 2);
	ui_lcd_grid(138, 34, 64, 48, 2);
	ui_box(UI_PANEL, 20, 160, 376, 66);
	ui_text(208, 178, label, 12, UI_TEXT, 1, 'c', 1);
	ui_text(208, 198, "is back from a walk. Its game was not", 10.5f, UI_SUB, 0, 'c', 1);
	ui_text(208, 213, "found then, so it waits in the walker slot.", 10.5f, UI_SUB, 0, 'c', 1);
	ui_target_bottom();
	ui_rect(0, 0, UI_BOT_W, UI_H, C2D_Color32(20, 36, 16, 60));
	float h = 46 + n * 16;
	float y = (UI_H - 24 - h) / 2;
	ui_box(UI_PANEL, 24, y, 272, h);
	ui_band(24, y, 272, 22, title, 12, 0);
	for (int i = 0; i < n; i++)
		ui_text(160, y + 36 + i * 16, lines[i], 11, UI_TEXT, 0, 'c', 1);
	if (footer_choice) {
		static const char *const l[] = { "B Back" }, *const r[] = { "X Put back", "A Send again" };
		ui_footer(l, 1, r, 2);
	} else {
		static const char *const r[] = { "A OK" };
		ui_footer(NULL, 0, r, 1);
	}
}

int ui_slot_waiting(const unsigned char *sprite, const char *label,
                    int (*put_back)(char *msg, int size))
{
	ui_image big;
	memset(&big, 0, sizeof(big));
	if (sprite)
		ui_image_from_walker(&big, sprite + WBX_SPRITE_SMALL_SIZE, 64, 48, 0);
	const char *ask[2] = { "Send it on another walk,", "or try to put it back in its game?" };
	int result = 0;
	while (aptMainLoop()) {
		sound_input();
		u32 d = hidKeysDown();
		if (d & KEY_B)
			break;
		if (d & KEY_A) {
			result = 1;
			break;
		}
		if (d & KEY_X) {
			char m[200] = "";
			put_back(m, sizeof(m));
			const char *lines[6];
			int n = 0;
			for (char *s = strtok(m, "\n"); s && n < 6; s = strtok(NULL, "\n"))
				lines[n++] = s;
			while (aptMainLoop()) {
				sound_input();
				if (hidKeysDown() & (KEY_A | KEY_B))
					break;
				if (ui_begin()) {
					draw_waiting(&big, label, lines, n, "Put it back", 0);
					ui_end();
				}
			}
			break;
		}
		if (ui_begin()) {
			draw_waiting(&big, label, ask, 2, "The walker slot is in use", 1);
			ui_end();
		}
	}
	ui_image_free(&big);
	return result;
}
