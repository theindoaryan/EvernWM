/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - tabs.c: linking, tabs and the branch graph.
 *
 * A tab is a ring of windows you linked by hand (Shift+Mouse2), up to MAXTAB
 * tabs of up to MAXMEM windows, numbered in the order they were made. The
 * branch overview also draws a minimum spanning tree over the window
 * centers. Links live in memory only. */
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "evern.h"

#define MAXLINK 32
#define MAXTAB  4
#define MAXMEM  8

static struct { struct client *a, *b; } links[MAXLINK];
static int nlinks;

static struct client *tabm[MAXTAB][MAXMEM];
static int tabn[MAXTAB], ntabs;

void
tabs_forget(struct client *c)
{
	int i, j = 0;

	for (i = 0; i < nlinks; i++)
		if (links[i].a != c && links[i].b != c)
			links[j++] = links[i];
	nlinks = j;
}

static int
indexof(struct client **cl, int n, const struct client *c)
{
	int i;

	for (i = 0; i < n; i++)
		if (cl[i] == c)
			return i;
	return -1;
}

/* Split the links into connected groups: tabm[t][0..tabn[t]), oldest first. */
static void
group(void)
{
	struct client *ep[2 * MAXLINK];
	int lab[2 * MAXLINK], n = 0, i, j, k, ch;

	for (i = 0; i < nlinks; i++)
		for (k = 0; k < 2; k++) {
			struct client *e = k ? links[i].b : links[i].a;

			if (indexof(ep, n, e) < 0) {
				lab[n] = n;
				ep[n++] = e;
			}
		}
	do {                    /* label every endpoint with its group's lowest index */
		ch = 0;
		for (i = 0; i < nlinks; i++) {
			int x = lab[indexof(ep, n, links[i].a)], y = lab[indexof(ep, n, links[i].b)];

			for (j = 0; x != y && j < n; j++)
				if (lab[j] == (x < y ? y : x)) {
					lab[j] = x < y ? x : y;
					ch = 1;
				}
		}
	} while (ch);
	for (ntabs = 0, i = 0; i < n && ntabs < MAXTAB; i++) {
		if (lab[i] != i)
			continue;
		for (tabn[ntabs] = 0, j = i; j < n && tabn[ntabs] < MAXMEM; j++)
			if (lab[j] == i)
				tabm[ntabs][tabn[ntabs]++] = ep[j];
		ntabs++;
	}
}

static int
tabof(const struct client *c)
{
	int t;

	for (t = 0; t < ntabs; t++)
		if (indexof((struct client **)tabm[t], tabn[t], c) >= 0)
			return t;
	return -1;
}

/* Add the link a-b, or remove it if it exists. False if the limits refuse it. */
bool
tabs_toggle(struct client *a, struct client *b)
{
	int i, ta, tb;

	if (!a || !b || a == b)
		return false;
	for (i = 0; i < nlinks; i++)
		if ((links[i].a == a && links[i].b == b) ||
		    (links[i].a == b && links[i].b == a)) {
			links[i] = links[--nlinks];
			return true;
		}
	group();
	ta = tabof(a);
	tb = tabof(b);
	if (nlinks >= MAXLINK)
		return false;
	if (ta < 0 && tb < 0 && ntabs >= MAXTAB)
		return false;           /* a fifth tab */
	if (ta >= 0 && tb >= 0 && ta != tb && tabn[ta] + tabn[tb] > MAXMEM)
		return false;
	if ((ta < 0) != (tb < 0) && tabn[ta < 0 ? tb : ta] >= MAXMEM)
		return false;
	links[nlinks].a = a;
	links[nlinks].b = b;
	nlinks++;
	return true;
}

static void
emit(char *out, size_t len, const char *kind, int a, int b)
{
	size_t at = strlen(out);

	if (at < len)
		snprintf(out + at, len - at, "%s %d %d\n", kind, a + 1, b + 1);
}

/* Prim's algorithm on squared center distances. */
static void
spanning(struct client **cl, int n, char *out, size_t len)
{
	bool in[MAXOV] = { false };
	long best[MAXOV];
	int from[MAXOV], i, j, k;

	for (i = 0; i < n; i++) {
		best[i] = LONG_MAX;
		from[i] = -1;
	}
	best[0] = 0;
	for (k = 0; k < n; k++) {
		for (j = -1, i = 0; i < n; i++)
			if (!in[i] && (j < 0 || best[i] < best[j]))
				j = i;
		in[j] = true;
		if (from[j] >= 0)
			emit(out, len, "edge", from[j], j);
		for (i = 0; i < n; i++) {
			long dx = (cl[i]->wx + cl[i]->ww / 2) - (cl[j]->wx + cl[j]->ww / 2);
			long dy = (cl[i]->wy + cl[i]->wh / 2) - (cl[j]->wy + cl[j]->wh / 2);

			if (!in[i] && dx * dx + dy * dy < best[i]) {
				best[i] = dx * dx + dy * dy;
				from[i] = j;
			}
		}
	}
}

/* Append "edge a b" lines (the branches, if autolinks) and "ring N a b c ..."
 * lines (your tabs) for these windows; numbers are 1-based positions in cl. */
size_t
tabs_dump(struct client **cl, int n, bool autolinks, char *out, size_t len)
{
	int t, i, k;

	if (autolinks && n > 1)
		spanning(cl, n, out, len);
	group();
	for (t = 0; t < ntabs; t++) {
		int idx[MAXMEM];

		for (k = 0, i = 0; i < tabn[t]; i++)
			if ((idx[k] = indexof(cl, n, tabm[t][i])) >= 0)
				k++;
		if (k < 2)
			continue;
		snprintf(out + strlen(out), len - strlen(out), "ring %d", t + 1);
		for (i = 0; i < k; i++)
			snprintf(out + strlen(out), len - strlen(out), " %d", idx[i] + 1);
		snprintf(out + strlen(out), len - strlen(out), "\n");
	}
	return strlen(out);
}

/* Fly to tab t: frame its windows, focus the one used last, show the strip. */
static void
go(int t)
{
	struct client *live[MAXMEM], *c;
	int i, k = 0, cur = 0;

	for (i = 0; i < tabn[t]; i++)
		if (clientvalid(tabm[t][i]) && tabm[t][i]->mon)
			live[k++] = tabm[t][i];
	if (!k)
		return;
	for (c = stack; c; c = c->snext) {
		i = indexof(live, k, c);
		if (i >= 0) {
			cur = i;
			break;
		}
	}
	selmon = live[cur]->mon;
	focus(live[cur]);
	branch_fit(live, k, false);
	strip_open(live, k, cur, t + 1, ntabs);
}

/* Shift+wheel: the next or previous tab (the first, if you are in none). */
void
tabs_step(int dir)
{
	int cur;

	group();
	if (!ntabs)
		return;
	cur = sel ? tabof(sel) : -1;
	go(cur < 0 ? (dir > 0 ? 0 : ntabs - 1) : (cur + dir + ntabs) % ntabs);
}
