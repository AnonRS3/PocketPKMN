// v0.81 (review finding 5 / E, owner: "Go 12" (all three)): see include/safe_file.h.
#include "safe_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SF_PATH 512

static int sf_exists(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	fclose(f);
	return 1;
}

// 1 = the file holds exactly these len bytes
static int sf_same(const char *path, const void *data, size_t len)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	const unsigned char *d = data;
	unsigned char stack_buf[1024];
	unsigned char *buf = malloc(16384);
	size_t bsz = buf ? 16384 : sizeof(stack_buf);
	if (!buf)
		buf = stack_buf;
	size_t at = 0;
	int ok = 1;
	while (ok) {
		size_t got = fread(buf, 1, bsz, f);
		if (got > len - at || memcmp(buf, d + at, got) != 0) {
			ok = 0;
			break;
		}
		at += got;
		if (got < bsz) {
			ok = (at == len) && !ferror(f);
			break;
		}
	}
	if (buf != stack_buf)
		free(buf);
	fclose(f);
	return ok;
}

int sf_write(const char *base, const void *data, size_t len)
{
	char tmp[SF_PATH], bak[SF_PATH];
	if (snprintf(tmp, sizeof(tmp), "%s.tmp", base) >= (int)sizeof(tmp) ||
	    snprintf(bak, sizeof(bak), "%s.bak", base) >= (int)sizeof(bak))
		return -1;
	FILE *f = fopen(tmp, "wb");
	if (!f)
		return -1;
	int ok = fwrite(data, 1, len, f) == len;
	if (fclose(f) != 0)
		ok = 0;
	if (!ok || !sf_same(tmp, data, len)) {
		remove(tmp); // base (the old file) is untouched
		return -1;
	}
	// from here the new content is complete in .tmp; every step below leaves a complete copy on the card
	remove(bak); // an old left-over (base is there, or .tmp is newer)
	int had = sf_exists(base);
	if (had && rename(base, bak) != 0) {
		remove(tmp);
		return -1;
	}
	if (rename(tmp, base) != 0) {
		if (had && rename(bak, base) == 0) // the old one back where the game reads it
			remove(tmp);
		return -1;
	}
	if (!sf_same(base, data, len))
		return -1; // .bak (the old one) is kept
	remove(bak);
	return 0;
}

int sf_pick(const char *base, sf_valid_fn valid, void *ctx, char *path, size_t n)
{
	snprintf(path, n, "%s", base);
	if (valid(base, ctx))
		return 0;
	int there = sf_exists(base);
	static const char *const ext[2] = {".tmp", ".bak"};
	for (int i = 0; i < 2; i++) {
		char alt[SF_PATH];
		if (snprintf(alt, sizeof(alt), "%s%s", base, ext[i]) >= (int)sizeof(alt) || !valid(alt, ctx))
			continue;
		if (there || rename(alt, base) != 0)
			snprintf(path, n, "%s", alt);
		return i + 1;
	}
	return -1;
}

int sf_text_valid(const char *path, void *ctx)
{
	const char *head = ctx;
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	size_t hl = strlen(head);
	char line[128];
	int ok = hl < sizeof(line) - 1 && fread(line, 1, hl + 1, f) == hl + 1 && memcmp(line, head, hl) == 0 &&
	         line[hl] == '\n';
	if (ok) {
		ok = fseek(f, 0, SEEK_END) == 0;
		if (ok) {
			long sz = ftell(f);
			if (sz < (long)(hl + 1))
				ok = 0;
			else if (sz > (long)(hl + 1))
				ok = fseek(f, -1, SEEK_END) == 0 && fgetc(f) == '\n';
		}
	}
	fclose(f);
	return ok;
}
