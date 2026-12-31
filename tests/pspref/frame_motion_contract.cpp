// SPDX-License-Identifier: GPL-3.0-only
// The scene and the 2D over it are told apart on the ways titles put a picture together.
#include "GPU/Common/PspllrFrameMotionRules.h"
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
using namespace PspllrFrameMotion;
static void Check(bool ok, int line) { if (!ok) { std::printf("frame_motion_contract.cpp:%d\n", line); std::exit(1); } }
#define CHECK(x) Check(bool(x), __LINE__)

struct Seen { int copies = 0, last = -1; bool scene = false, split = false; };
// C clear, 3 perspective, s 2D on part of the screen, f a fade, F a flat full screen, g a glow blended from an
// image without 3D, d a dimmed screen (black, 200 of 255), b a picture blended from another scene, B the same drawn opaque, p an opaque picture, i itself.
static Seen Draw(Composition &c, const char *picture) {
	Seen seen;
	for (int i = 0; picture[i]; ++i) {
		Batch batch;
		Source source = Source::Other;
		switch (picture[i]) {
		case 'C': batch.clears = true; break;
		case '3': batch.perspective = true; break;
		case 'f': batch.covers = true; break;
		case 'd': batch.covers = true; batch.Flat(0xC8000000, 0, 2, 3, 0, 0); break;
		case 'F': batch.covers = batch.opaque = true; break;
		case 'g': batch.covers = true; batch.texture = 1; break;
		case 'b': batch.covers = true; batch.texture = 1; source = Source::Scene; break;
		case 'B': batch.covers = batch.opaque = true; batch.texture = 1; source = Source::Scene; break;
		case 'p': batch.covers = batch.opaque = true; batch.texture = 1; break;
		case 'i': batch.covers = batch.opaque = true; batch.texture = 1; source = Source::Itself; break;
		default: break;
		}
		if (c.Notice(batch, source)) { ++seen.copies; seen.last = i; }
	}
	seen.scene = c.Scene();
	seen.split = c.Split();
	CHECK(c.Copies() >= seen.copies);
	return seen;
}
static Seen Draw(const char *picture) { Composition c; return Draw(c, picture); }

int main() {
	// Recorded pictures: a field, a fight, a pause menu. The last copy is the one before the HUD, and the
	// fades at the end, which change nothing yet, do not make it the scene again.
	Seen s = Draw("C333s333gfsssfsfsfsf");
	CHECK(s.scene && s.split && s.copies == 2 && s.last == 10);
	s = Draw("C333s333sssfsssff");
	CHECK(s.scene && s.split && s.copies == 2 && s.last == 8);
	s = Draw("C333s333gfsssff");
	CHECK(s.scene && s.split && s.last == 10);
	// 3D without any 2D: the finished picture is the scene.
	s = Draw("C333");
	CHECK(s.scene && !s.split && !s.copies);
	s = Draw("C333s333gff");
	CHECK(s.scene && !s.split);
	// 3D last, over the 2D.
	s = Draw("C333sss3");
	CHECK(s.scene && !s.split);
	// Only 2D: story pictures, menus, movies.
	for (const char *flat : {"Csssfsssff", "Cp", "CpsssF", "ps", "CssssssF"}) { s = Draw(flat); CHECK(!s.scene && !s.split && !s.copies); }
	// Another full picture over the 3D: nothing of it is left to show.
	s = Draw("C333pss");
	CHECK(!s.scene && !s.split);
	s = Draw("C333Fss");
	CHECK(!s.scene && !s.split);
	// A scene drawn elsewhere and brought in, opaque or blended.
	for (const char *brought : {"CBsss", "Cbsss"}) { s = Draw(brought); CHECK(s.scene && s.split && s.copies == 1 && s.last == 2); }
	// An effect on the image itself keeps its scene.
	s = Draw("C333isss");
	CHECK(s.scene && s.split && s.copies == 1);
	// Too many changes: taken whole, and the copying ends.
	s = Draw("C3s3s3s3s3s3s3s3s3s");
	CHECK(s.scene && !s.split && s.copies == Composition::MaxCopies);
	// The next picture starts anew, also without a clear; a copy that failed is none.
	Composition c;
	Draw(c, "C3s");
	CHECK(c.Split());
	c.Fresh();
	CHECK(!Draw(c, "ss").scene);
	Draw(c, "3s");
	CHECK(c.Split());
	c.Lost();
	CHECK(c.Scene() && !c.Split());
	// Flat fades after the last copy are known, one over the other; the rest of them is not.
	const auto near = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
	Composition dimmed;
	CHECK(Draw(dimmed, "C333sdsfs").split && near(dimmed.Veil().left, 55 / 255.f) && dimmed.Veil().color[0] == 0);
	Draw(dimmed, "C333sdsds");
	CHECK(near(dimmed.Veil().left, 55 / 255.f * 55 / 255.f));
	Draw(dimmed, "C333sds3s");
	CHECK(dimmed.Veil().left == 1);
	Draw(dimmed, "C333ds");  // Over the scene itself: it is in the copy.
	CHECK(dimmed.Split() && dimmed.Veil().left == 1);
	const float slack = dimmed.Veil().slack;
	Batch batch;
	batch.Flat(0x00FFFFFF, 0, 2, 3, 0, 0);  // Nothing to see, nothing to allow for.
	CHECK(batch.flat && batch.left == 1 && batch.color[1] == 0);
	batch.covers = true;
	dimmed.Notice(batch, Source::Other);
	CHECK(dimmed.Veil().left == 1 && dimmed.Veil().slack == slack);
	batch = {};
	batch.Flat(0x80FF8040, 0, 2, 3, 0, 0);
	CHECK(batch.flat && near(batch.left, 127 / 255.f) && near(batch.color[0], 64 / 255.f * 128 / 255.f) && near(batch.color[2], 128 / 255.f));
	batch = {};
	batch.Flat(0x40FF8040, 0, 6, 10, 0, 0xFFFFFF);  // A flash that only adds.
	CHECK(batch.flat && batch.left == 1 && near(batch.color[2], 128 / 255.f));
	// Subtracting, a factor taken from the picture, and another one for every channel.
	batch = {};
	batch.Flat(0x80FFFFFF, 1, 2, 3, 0, 0);
	batch.Flat(0x80FFFFFF, 0, 0, 3, 0, 0);
	batch.Flat(0x80FFFFFF, 0, 2, 0, 0, 0);
	batch.Flat(0x80FFFFFF, 0, 2, 10, 0, 0x102030);
	CHECK(!batch.flat);
	std::puts("ok");
}
