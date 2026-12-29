// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// PSPLLR's on-screen keyboard: input modes, key grid, editing, kana-kanji conversion and
// the result the title reads. No emulator types, so osk_test.py can compile it alone.
// Facts, sources and the known differences are in runtime/README.md.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <string>
#include <utility>
#include <vector>
#include "PspllrDialog.h"

namespace PspllrOsk {

using namespace PspllrDialog;

enum Allow : uint32_t {
	DIGIT = 0x1, SYMBOL = 0x2, LOWER = 0x4, UPPER = 0x8,
	FW_DIGIT = 0x100, FW_SYMBOL = 0x200, FW_LOWER = 0x400, FW_UPPER = 0x800,
	HIRAGANA = 0x1000, HALF_KATAKANA = 0x2000, KATAKANA = 0x4000, KANJI = 0x8000,
	RUSSIAN_LOWER = 0x10000, RUSSIAN_UPPER = 0x20000, HANGUL = 0x40000, URL = 0x80000,
};

enum class Mode { Hiragana, Katakana, WideLatin, WideDigit, Latin, Accent, Digit, Russian, Web, FullLatin, FullKorean, FullRussian, Count };
inline bool FullPage(Mode mode) { return mode >= Mode::FullLatin; }
inline bool WidePage(Mode mode) { return mode <= Mode::WideDigit; }
// Pages whose characters stay unsettled until Enter, R or another command settles them.
inline bool Unsettled(Mode mode) { return !FullPage(mode) && mode != Mode::Digit && mode != Mode::WideDigit && mode != Mode::Web; }

enum class Press { Up, Down, Left, Right, Push, Cancel, Erase, Space, Enter, Mode, CursorLeft, CursorRight };
enum class Do { Type, Space, Enter, Cancel, CursorLeft, CursorUp, CursorDown, CursorRight, Erase, Help, Variant, NewLine, Shift, Caps };
enum class Result { Unchanged, Cancelled, Changed };
enum class Shape { Command, Small, Pad, Full, Bottom };

struct Key {
	Do action;
	Shape shape;
	// Centre in the 480x272 frame, and size.
	int x, y, w, h, row;
	// What repeated taps step through. One character each, except on the web page.
	Texts cycle;
};

inline uint32_t Class(char16_t c) {
	if (c >= u'0' && c <= u'9') return DIGIT;
	if (c >= u'a' && c <= u'z') return LOWER;
	if (c >= u'A' && c <= u'Z') return UPPER;
	if (c < 0x7f) return SYMBOL;
	if (c >= 0xc0 && c <= 0x24f && c != 0xd7 && c != 0xf7) return (c >= 0xdf && c <= 0xff) || (c > 0xff && (c & 1)) ? LOWER : UPPER;
	if (c >= u'０' && c <= u'９') return FW_DIGIT;
	if (c >= u'ａ' && c <= u'ｚ') return FW_LOWER;
	if (c >= u'Ａ' && c <= u'Ｚ') return FW_UPPER;
	if (c >= 0x3041 && c <= 0x3096) return HIRAGANA;
	if (c >= 0x30a1 && c <= 0x30f6) return KATAKANA | HALF_KATAKANA;
	if (c == u'ー') return HIRAGANA | KATAKANA | HALF_KATAKANA;
	if (c == 0x451 || (c >= 0x430 && c <= 0x44f)) return RUSSIAN_LOWER;
	if (c == 0x401 || (c >= 0x410 && c <= 0x42f)) return RUSSIAN_UPPER;
	if ((c >= 0x3131 && c <= 0x3163) || (c >= 0xac00 && c <= 0xd7a3)) return HANGUL;
	if ((c >= 0x4e00 && c <= 0x9fff) || c == u'々' || c == u'〆') return KANJI;
	return FW_SYMBOL;
}
// A field that names nothing accepts everything. URL fields take the ASCII set.
inline bool Allowed(uint32_t mask, char16_t c) {
	return mask == 0 || (Class(c) & mask) != 0 || ((mask & URL) && c > u' ' && c < 0x7f);
}
inline bool Allowed(uint32_t mask, const Text &text) {
	return std::all_of(text.begin(), text.end(), [mask](char16_t c) { return Allowed(mask, c); });
}

// Keys 1-9, then the bottom row's middle key. The bottom corners are actions.
// Kana: the row, its voiced forms, its small ones, then marks. Letters: as on a telephone. Marks:
// first those the key shows, then the ones names and messages need most.
inline Texts PadCycle(Mode mode, int key) {
	if (mode == Mode::Web) {
		static const Texts web[10] = {
			{u".com", u".net", u".org", u".info"}, {u"https://", u"http://", u"www."}, {u".jp", u".co.jp", u".ne.jp", u".or.jp"},
			{u".co.uk", u".uk", u".ie", u".eu"}, {u".de", u".fr", u".it", u".es", u".nl", u".pt", u".ru", u".kr"}, {u".html", u".htm", u".php"},
			{u".gif", u".jpg", u".png"}, {u"/", u"?", u"=", u"&", u"%", u"#"}, {u"-", u"_", u"~", u"+"}, {u"@", u".", u":"},
		};
		return web[key];
	}
	static const char16_t *const table[][10] = {
		{u"あいうえおぁぃぅぇぉ", u"かきくけこがぎぐげご", u"さしすせそざじずぜぞ", u"たちつてとだぢづでどっ", u"なにぬねの",
		 u"はひふへほばびぶべぼぱぴぷぺぽ", u"まみむめも", u"やゆよゃゅょ", u"らりるれろ", u"わをんー、。・！？"},
		{u"アイウエオヴァィゥェォ", u"カキクケコガギグゲゴ", u"サシスセソザジズゼゾ", u"タチツテトダヂヅデドッ", u"ナニヌネノ",
		 u"ハヒフヘホバビブベボパピプペポ", u"マミムメモ", u"ヤユヨャュョ", u"ラリルレロ", u"ワヲンヮー、。・！？～"},
		{u"．＠，？！－’”：；（）「」［］｛｝＜＞｀１", u"ａｂｃＡＢＣ２", u"ｄｅｆＤＥＦ３", u"ｇｈｉＧＨＩ４", u"ｊｋｌＪＫＬ５",
		 u"ｍｎｏＭＮＯ６", u"ｐｑｒｓＰＱＲＳ７", u"ｔｕｖＴＵＶ８", u"ｗｘｙｚＷＸＹＺ９", u"／＝＋＊＿～＃％＆￥＄＾｜＼０"},
		{u"１", u"２", u"３", u"４", u"５", u"６", u"７", u"８", u"９", u"０"},
		{u".@,?!-'\":;()[]{}<>`1", u"abcABC2", u"defDEF3", u"ghiGHI4", u"jklJKL5", u"mnoMNO6", u"pqrsPQRS7", u"tuvTUV8", u"wxyzWXYZ9", u"/=+*_~#%&$^|\\0"},
		{u".@,?!¿¡-'\":;()«»1", u"abcàáâãäåæçABCÀÁÂÃÄÅÆÇ2", u"defèéêëDEFÈÉÊË3", u"ghiìíîïGHIÌÍÎÏ4", u"jklJKL5",
		 u"mnoñòóôõöøœMNOÑÒÓÔÕÖØŒ6", u"pqrsßPQRS7", u"tuvùúûüTUVÙÚÛÜ8", u"wxyzýÿWXYZÝŸ9", u"/=+*_~#%&€$£0"},
		{u"1", u"2", u"3", u"4", u"5", u"6", u"7", u"8", u"9", u"0"},
		{u".@,?!-'\":;()[]{}<>`1", u"абвгАБВГ2", u"деёжзДЕЁЖЗ3", u"ийклИЙКЛ4", u"мнопМНОП5", u"рстуРСТУ6", u"фхцчФХЦЧ7", u"шщъыШЩЪЫ8", u"ьэюяЬЭЮЯ9", u"/=+*_~#%&$^|\\0"},
	};
	Texts cycle;
	for (const char16_t *c = table[(int)mode][key]; *c; ++c) cycle.push_back(Text(1, *c));
	return cycle;
}
// What the bottom-left key steps the character before the cursor through.
inline const std::vector<std::u16string> &Variants() {
	static const std::vector<std::u16string> sets = {
		u"あぁ", u"いぃ", u"うぅ", u"えぇ", u"おぉ", u"かが", u"きぎ", u"くぐ", u"けげ", u"こご", u"さざ", u"しじ", u"すず", u"せぜ", u"そぞ",
		u"ただ", u"ちぢ", u"つっづ", u"てで", u"とど", u"はばぱ", u"ひびぴ", u"ふぶぷ", u"へべぺ", u"ほぼぽ", u"やゃ", u"ゆゅ", u"よょ",
		u"アァ", u"イィ", u"ウゥヴ", u"エェ", u"オォ", u"カガ", u"キギ", u"クグ", u"ケゲ", u"コゴ", u"サザ", u"シジ", u"スズ", u"セゼ", u"ソゾ",
		u"タダ", u"チヂ", u"ツッヅ", u"テデ", u"トド", u"ハバパ", u"ヒビピ", u"フブプ", u"ヘベペ", u"ホボポ", u"ヤャ", u"ユュ", u"ヨョ", u"ワヮ",
		u"ёЁ", u"œŒ", u"ÿŸ",
	};
	return sets;
}
inline char16_t Variant(char16_t c) {
	if ((c >= u'a' && c <= u'z') || (c >= u'ａ' && c <= u'ｚ')) return c - 32;
	if ((c >= u'A' && c <= u'Z') || (c >= u'Ａ' && c <= u'Ｚ')) return c + 32;
	if ((c >= 0xe0 && c <= 0xfe && c != 0xf7) || (c >= 0x430 && c <= 0x44f)) return c - 32;
	if ((c >= 0xc0 && c <= 0xde && c != 0xd7) || (c >= 0x410 && c <= 0x42f)) return c + 32;
	for (const auto &set : Variants()) {
		const size_t at = set.find(c);
		if (at != set.npos) return set[(at + 1) % set.size()];
	}
	return c;
}

// The full page is a personal computer's keyboard: the ANSI key order in four rows of twelve (the
// grave accent and backslash close rows three and four), or the same with the standard Korean
// (KS X 5002) and Russian letters.
inline const char16_t *FullKeys(Mode mode, bool shift) {
	switch (mode) {
	case Mode::FullKorean: return shift ? u"!@#$%^&*()_+ㅃㅉㄸㄲㅆㅛㅕㅑㅒㅖ{}ㅁㄴㅇㄹㅎㅗㅓㅏㅣ:\"~ㅋㅌㅊㅍㅠㅜㅡ<>?|" : u"1234567890-=ㅂㅈㄷㄱㅅㅛㅕㅑㅐㅔ[]ㅁㄴㅇㄹㅎㅗㅓㅏㅣ;'`ㅋㅌㅊㅍㅠㅜㅡ,./\\";
	case Mode::FullRussian: return shift ? u"!\"#;%:?*()_+ЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЁЯЧСМИТЬБЮ,|" : u"1234567890-=йцукенгшщзхъфывапролджэёячсмитьбю.\\";
	default: return shift ? u"!@#$%^&*()_+QWERTYUIOP{}ASDFGHJKL:\"~ZXCVBNM<>?|" : u"1234567890-=qwertyuiop[]asdfghjkl;'`zxcvbnm,./\\";
	}
}

// Two-set Hangul: jamo compose into the syllable before the cursor.
struct Hangul {
	static constexpr const char16_t *L = u"ㄱㄲㄴㄷㄸㄹㅁㅂㅃㅅㅆㅇㅈㅉㅊㅋㅌㅍㅎ";
	static constexpr const char16_t *V = u"ㅏㅐㅑㅒㅓㅔㅕㅖㅗㅘㅙㅚㅛㅜㅝㅞㅟㅠㅡㅢㅣ";
	static constexpr const char16_t *T = u" ㄱㄲㄳㄴㄵㄶㄷㄹㄺㄻㄼㄽㄾㄿㅀㅁㅂㅄㅅㅆㅇㅈㅊㅋㅌㅍㅎ";
	static int Find(const char16_t *list, char16_t c) {
		for (int i = 0; list[i]; ++i) if (list[i] == c) return i;
		return -1;
	}
	static char16_t Pair(char16_t a, char16_t b) {
		static const std::u16string pairs = u"ㅗㅏㅘㅗㅐㅙㅗㅣㅚㅜㅓㅝㅜㅔㅞㅜㅣㅟㅡㅣㅢㄱㅅㄳㄴㅈㄵㄴㅎㄶㄹㄱㄺㄹㅁㄻㄹㅂㄼㄹㅅㄽㄹㅌㄾㄹㅍㄿㄹㅎㅀㅂㅅㅄ";
		for (size_t i = 0; i < pairs.size(); i += 3) if (pairs[i] == a && pairs[i + 1] == b) return pairs[i + 2];
		return 0;
	}
	static void Split(char16_t c, char16_t &a, char16_t &b) {
		static const std::u16string pairs = u"ㅗㅏㅘㅗㅐㅙㅗㅣㅚㅜㅓㅝㅜㅔㅞㅜㅣㅟㅡㅣㅢㄱㅅㄳㄴㅈㄵㄴㅎㄶㄹㄱㄺㄹㅁㄻㄹㅂㄼㄹㅅㄽㄹㅌㄾㄹㅍㄿㄹㅎㅀㅂㅅㅄ";
		a = 0; b = c;
		for (size_t i = 0; i < pairs.size(); i += 3) if (pairs[i + 2] == c) { a = pairs[i]; b = pairs[i + 1]; }
	}
	static char16_t Make(int l, int v, int t) { return (char16_t)(0xac00 + (l * 21 + v) * 28 + t); }
	// Returns one or two characters that replace `last`; empty when `jamo` starts a new one.
	static std::u16string Add(char16_t last, char16_t jamo) {
		const int v = Find(V, jamo);
		if (last >= 0xac00 && last <= 0xd7a3) {
			const int s = last - 0xac00, l = s / 588, m = s % 588 / 28, t = s % 28;
			if (v >= 0) {
				if (!t) {
					const char16_t both = Pair(V[m], jamo);
					return both ? std::u16string(1, Make(l, Find(V, both), 0)) : u"";
				}
				// The final consonant, or the second of a pair, moves on to the new syllable.
				char16_t stay, move;
				Split(T[t], stay, move);
				return std::u16string{Make(l, m, stay ? Find(T, stay) : 0), Make(Find(L, move), v, 0)};
			}
			const char16_t final = t ? Pair(T[t], jamo) : jamo;
			const int index = final ? Find(T, final) : -1;
			return index > 0 ? std::u16string(1, Make(l, m, index)) : u"";
		}
		const int l = Find(L, last);
		if (l >= 0 && v >= 0) return std::u16string(1, Make(l, v, 0));
		if (v >= 0 && Find(V, last) >= 0 && Pair(last, jamo)) return std::u16string(1, Pair(last, jamo));
		return u"";
	}
	// One step back inside a syllable; 0 removes it.
	static char16_t Remove(char16_t c) {
		char16_t a, b;
		if (c >= 0xac00 && c <= 0xd7a3) {
			const int s = c - 0xac00, l = s / 588, m = s % 588 / 28, t = s % 28;
			if (t) { Split(T[t], a, b); return Make(l, m, a ? Find(T, a) : 0); }
			Split(V[m], a, b);
			return a ? Make(l, Find(V, a), 0) : L[l];
		}
		Split(c, a, b);
		return a;
	}
};

// Readings and their written forms, from the packaged SKK dictionary (UTF-8, sorted by
// reading: "reading/form/form"). A reading ending in a letter is a stem whose ending
// starts with that consonant.
class Dictionary {
public:
	bool Load(std::string bytes) {
		data_ = std::move(bytes);
		lines_.clear();
		for (size_t at = 0; at < data_.size();) {
			size_t end = data_.find('\n', at);
			if (end == data_.npos) end = data_.size();
			if (end > at && data_[at] != '#') lines_.push_back({(uint32_t)at, (uint32_t)(end - at)});
			at = end + 1;
		}
		return !lines_.empty();
	}
	bool Empty() const { return lines_.empty(); }
	Texts Find(const Text &reading, char stem = 0) const {
		std::string key = Utf8(reading);
		if (stem) key += stem;
		key += '/';
		auto line = std::lower_bound(lines_.begin(), lines_.end(), key, [this](const Line &l, const std::string &k) { return data_.compare(l.at, l.size, k) < 0; });
		if (line == lines_.end() || data_.compare(line->at, key.size(), key) != 0) return {};
		return Forms(data_.substr(line->at + key.size(), line->size - key.size()));
	}

private:
	struct Line { uint32_t at, size; };
	static Texts Forms(const std::string &list) {
		Texts forms(1);
		for (size_t i = 0; i < list.size();) {
			const uint8_t b = (uint8_t)list[i];
			const int size = b < 0x80 ? 1 : b < 0xe0 ? 2 : 3;
			if (i + size > list.size()) break;
			if (b == '/') forms.push_back(u"");
			else if (size == 1) forms.back() += (char16_t)b;
			else if (size == 2) forms.back() += (char16_t)((b & 31) << 6 | (list[i + 1] & 63));
			else forms.back() += (char16_t)((b & 15) << 12 | (list[i + 1] & 63) << 6 | (list[i + 2] & 63));
			i += size;
		}
		return forms;
	}
	std::string data_;
	std::vector<Line> lines_;
};

// One phrase of the text being converted.
struct Segment {
	Text reading;
	Texts choices;
	int choice = 0;
	float cost = 0;
	const Text &Written() const { return choices[choice]; }
};

inline Text Katakana(Text text) {
	for (char16_t &c : text) if (c >= 0x3041 && c <= 0x3096) c += 0x60;
	return text;
}
// The romaji consonant a kana starts with, which is how stems are filed.
inline char Consonant(char16_t c) {
	struct Row { const char16_t *kana; char letter; };
	static const Row rows[] = {{u"かきくけこ", 'k'}, {u"がぎぐげご", 'g'}, {u"さしすせそ", 's'}, {u"ざずぜぞ", 'z'}, {u"じ", 'j'}, {u"たちつてとっ", 't'}, {u"だぢづでど", 'd'},
		{u"なにぬねのん", 'n'}, {u"はひふへほ", 'h'}, {u"ばびぶべぼ", 'b'}, {u"ぱぴぷぺぽ", 'p'}, {u"まみむめも", 'm'}, {u"やゆよ", 'y'}, {u"らりるれろ", 'r'}, {u"わを", 'w'},
		{u"あ", 'a'}, {u"い", 'i'}, {u"う", 'u'}, {u"え", 'e'}, {u"お", 'o'}};
	for (const Row &row : rows) for (const char16_t *k = row.kana; *k; ++k) if (*k == c) return row.letter;
	return 0;
}

// Everything `reading` can be written as, best first; the kana themselves always close the list.
inline Segment Convert(const Dictionary &dictionary, const Text &reading, uint32_t mask) {
	static const Texts particles = {u"は", u"が", u"を", u"に", u"の", u"で", u"と", u"も", u"へ", u"や", u"か", u"だ", u"な", u"ね", u"よ", u"から", u"まで", u"より", u"です",
		u"には", u"では", u"とは", u"への", u"との", u"での", u"など", u"だけ", u"ですね", u"ですか", u"ですよ", u"だね", u"だよ", u"さん", u"くん", u"ちゃん", u"さま"};
	// What can follow the first kana of an inflected ending.
	static const Texts endings = {u"", u"た", u"て", u"だ", u"で", u"る", u"れ", u"り", u"ば", u"う", u"い", u"く", u"ず", u"ぬ", u"ない", u"たい", u"ます", u"しい", u"れる", u"せる", u"れば",
		u"った", u"って", u"いた", u"いて", u"んだ", u"んで", u"かった", u"くて", u"くない", u"ました", u"ません", u"なかった", u"ている", u"ていた", u"しく", u"しさ", u"さ", u"み"};
	Segment out;
	out.reading = reading;
	out.cost = 2 + 0.5f * reading.size();
	auto add = [&](const Texts &forms, const Text &tail, float cost) {
		for (const Text &form : forms) {
			const Text whole = form + tail;
			if (form.empty() || !Allowed(mask, whole) || std::find(out.choices.begin(), out.choices.end(), whole) != out.choices.end()) continue;
			out.choices.push_back(whole);
			out.cost = std::min(out.cost, cost);
		}
	};
	add(dictionary.Find(reading), u"", 1);
	for (size_t head = reading.size(); --head > 0;) {
		const Text tail = reading.substr(head);
		if (std::find(particles.begin(), particles.end(), tail) != particles.end()) add(dictionary.Find(reading.substr(0, head)), tail, 1.1f);
	}
	for (size_t head = reading.size(); --head > 0 && reading.size() - head <= 5;) {
		const Text tail = reading.substr(head);
		if (std::find(endings.begin(), endings.end(), tail.substr(1)) == endings.end()) continue;
		if (const char stem = Consonant(tail[0])) add(dictionary.Find(reading.substr(0, head), stem), tail, 1.1f + 0.08f * tail.size());
	}
	const float cost = out.cost;
	add({reading, Katakana(reading)}, u"", cost);
	if (out.choices.empty()) out.choices.push_back(reading);
	return out;
}
// The split into phrases that costs least.
inline std::vector<Segment> Phrases(const Dictionary &dictionary, const Text &reading, uint32_t mask) {
	const int size = (int)reading.size(), longest = 16;
	std::vector<float> best(size + 1, 1e9f);
	std::vector<Segment> last(size + 1);
	best[0] = 0;
	for (int end = 1; end <= size; ++end) {
		for (int from = std::max(0, end - longest); from < end; ++from) {
			Segment one = Convert(dictionary, reading.substr(from, end - from), mask);
			if (best[from] + one.cost < best[end]) { best[end] = best[from] + one.cost; last[end] = std::move(one); }
		}
	}
	std::vector<Segment> out;
	for (int end = size; end > 0;) {
		const int length = (int)last[end].reading.size();
		out.insert(out.begin(), std::move(last[end]));
		end -= length;
	}
	return out;
}

// Where a character of the text field stands.
struct Spot { float x; int line; };

class Keyboard {
public:
	Text text;
	int cursor = 0;
	// Characters from here to the cursor are not settled yet.
	int start = 0;
	Mode mode = Mode::Hiragana;
	int selected = 0;
	bool shift = false, caps = false;
	// The entry before the cursor is still being chosen by repeated taps.
	bool pending = false;
	int pendingKey = 0, pendingStep = 0, pendingSize = 0;
	bool composing = false;
	bool help = false, asking = false, done = false;
	Result result = Result::Unchanged;
	uint32_t mask = 0;
	int limit = 0, lines = 1;
	// The field's language picks the pages, the system's the wording and whether kana convert.
	int language = ENGLISH, system = ENGLISH;
	// Conversion: the phrases that make up the unsettled text, the first one being chosen.
	std::vector<Segment> phrases;
	bool listing = false;
	// Set by the owner; neither is part of the state.
	const Dictionary *dictionary = nullptr;
	std::function<float(char16_t)> advance;

	void Begin(int uiLanguage, int fieldLanguage, uint32_t allow, int lineCount, int maxLength, const Text &initial) {
		const Dictionary *const words = dictionary;
		const std::function<float(char16_t)> measure = advance;
		*this = Keyboard();
		dictionary = words;
		advance = measure;
		limit = std::max(maxLength, 0);
		lines = lineCount;
		mask = allow;
		text = initial.substr(0, (size_t)limit);
		cursor = start = (int)text.size();
		system = uiLanguage >= 0 && uiLanguage < LANGUAGES ? uiLanguage : ENGLISH;
		// Field languages count from 1; 0 follows the system language.
		language = fieldLanguage > 0 ? fieldLanguage - 1 : system;
		if (language < 0 || language >= LANGUAGES) language = ENGLISH;
		// A mask no page can serve, such as kanji alone, must not lock the player out.
		if (Modes().empty()) mask = 0;
		mode = Modes().front();
		Home();
	}

	// The pages SELECT steps through: the language's own, as far as the field takes them. A field
	// that only takes another language's characters gets that language's pages.
	std::vector<Mode> Modes() const {
		static const std::vector<Mode> japanese = {Mode::Hiragana, Mode::Katakana, Mode::WideLatin, Mode::WideDigit, Mode::Latin, Mode::Digit, Mode::Web, Mode::FullLatin};
		static const std::vector<Mode> korean = {Mode::FullKorean, Mode::Latin, Mode::Digit, Mode::Web, Mode::FullLatin};
		static const std::vector<Mode> russian = {Mode::Russian, Mode::Latin, Mode::Digit, Mode::Web, Mode::FullRussian, Mode::FullLatin};
		static const std::vector<Mode> latin = {Mode::Latin, Mode::Accent, Mode::Digit, Mode::Web, Mode::FullLatin};
		static const std::vector<Mode> chinese = {Mode::Latin, Mode::Digit, Mode::Web, Mode::FullLatin};
		std::vector<Mode> out;
		for (Mode m : language == JAPANESE ? japanese : language == KOREAN ? korean : language == RUSSIAN ? russian : language >= CHINESE_T ? chinese : latin)
			if (Usable(m)) out.push_back(m);
		for (int i = 0; out.empty() && i < (int)Mode::Count; ++i) if (Usable((Mode)i)) out.push_back((Mode)i);
		return out;
	}
	// Whether the field takes what a page is for; shared marks and digits do not count.
	bool Usable(Mode m) const {
		static const uint32_t own[] = {
			HIRAGANA, KATAKANA | HALF_KATAKANA, FW_LOWER | FW_UPPER | FW_SYMBOL, FW_DIGIT, LOWER | UPPER | SYMBOL | URL, LOWER | UPPER, DIGIT | URL,
			RUSSIAN_LOWER | RUSSIAN_UPPER, URL, LOWER | UPPER | URL, HANGUL, RUSSIAN_LOWER | RUSSIAN_UPPER,
		};
		return mask == 0 || (mask & own[(int)m]) != 0;
	}
	Texts Filter(const Texts &cycle) const {
		Texts kept;
		for (const Text &entry : cycle) if (Allowed(mask, entry)) kept.push_back(entry);
		return kept;
	}
	bool Full() const { return (int)text.size() >= limit; }
	bool Shifted() const { return shift != caps; }
	bool Converting() const { return !phrases.empty(); }
	// Whether Triangle converts now instead of adding a space.
	bool Convertible() const {
		if (!dictionary || dictionary->Empty() || system != JAPANESE || (mask && !(mask & KANJI)) || start >= cursor) return false;
		return std::all_of(text.begin() + start, text.begin() + cursor, [](char16_t c) { return Class(c) & HIRAGANA; });
	}

	std::vector<Key> Keys() const {
		std::vector<Key> keys;
		// Rows, columns and sizes measured in the manuals' captures (runtime/README.md).
		static const Do command[] = {Do::Space, Do::Enter, Do::Cancel};
		static const Do small[] = {Do::CursorLeft, Do::CursorUp, Do::CursorDown, Do::CursorRight, Do::Erase, Do::Help};
		// The full page goes on with the small keys' columns, spread below the text field.
		static const int column[] = {23, 62, 100, 139, 177, 216, 257, 296, 335, 375, 414, 453};
		for (int i = 0; i < 3; ++i) keys.push_back({command[i], Shape::Command, 43 + 77 * i, 46, 72, 30, 0, {}});
		for (int i = 0; i < 6; ++i) keys.push_back({small[i], Shape::Small, column[i], 82, 34, 30, 1, {}});
		if (!FullPage(mode)) {
			for (int i = 0; i < 12; ++i) {
				const Do action = i == 9 ? Do::Variant : i == 11 ? Do::NewLine : Do::Type;
				keys.push_back({action, Shape::Pad, 43 + 77 * (i % 3), 118 + 36 * (i / 3), 72, 30, 2 + i / 3, action == Do::Type ? Filter(PadCycle(mode, i == 10 ? 9 : i)) : Texts()});
			}
			return keys;
		}
		// Five rows between the small keys and the lower rule.
		const Text plain = FullKeys(mode, false), other = FullKeys(mode, true);
		for (int i = 0; i < (int)plain.size(); ++i) {
			// Caps turns letters round and leaves the rest alone.
			const bool letter = (Class(plain[i]) & (LOWER | RUSSIAN_LOWER)) != 0;
			keys.push_back({Do::Type, Shape::Full, column[i % 12], 114 + 27 * (i / 12), 34, 22, 2 + i / 12, Filter({Text(1, (letter ? Shifted() : shift) ? other[i] : plain[i])})});
		}
		keys.push_back({Do::Shift, Shape::Bottom, 43, 222, 72, 22, 6, {}});
		keys.push_back({Do::Caps, Shape::Bottom, 120, 222, 72, 22, 6, {}});
		keys.push_back({Do::Space, Shape::Bottom, 276, 222, 230, 22, 6, {}});
		keys.push_back({Do::NewLine, Shape::Bottom, 434, 222, 72, 22, 6, {}});
		return keys;
	}

	// The text field's layout: one spot for each character and one for the end.
	// The panel's 230 less its margins of 7 and 12 for the marks that more lines get.
	static constexpr float kWidth = 204;
	std::vector<Spot> Spots() const {
		std::vector<Spot> spots;
		Spot pen{0, 0};
		for (char16_t c : text) {
			const float w = c == u'\n' ? 0 : advance ? advance(c) : c < 0x250 ? 7.5f : 15;
			if (pen.x + w > kWidth) pen = {0, pen.line + 1};
			spots.push_back(pen);
			pen.x += w;
			if (c == u'\n') pen = {0, pen.line + 1};
		}
		spots.push_back(pen);
		return spots;
	}

	void Handle(Press press) {
		if (done) return;
		if (asking) {
			if (press == Press::Push) { text.clear(); cursor = start = 0; result = Result::Cancelled; done = true; }
			else if (press == Press::Cancel) asking = false;
			return;
		}
		if (help) {
			if (press == Press::Push || press == Press::Cancel) help = false;
			return;
		}
		if (Converting() && Choose(press)) return;
		switch (press) {
		case Press::Up: Move(0, -1); break;
		case Press::Down: Move(0, 1); break;
		case Press::Left: Move(-1, 0); break;
		case Press::Right: Move(1, 0); break;
		case Press::Push: { const auto keys = Keys(); Act(keys[selected].action, keys[selected].cycle); break; }
		case Press::Cancel: Act(Do::Cancel); break;
		case Press::Erase: Act(Do::Erase); break;
		case Press::Space: Act(Do::Space); break;
		case Press::Enter: Act(Do::Enter); break;
		case Press::CursorLeft: Act(Do::CursorLeft); break;
		case Press::CursorRight: Act(Do::CursorRight); break;
		case Press::Mode: NextMode(); break;
		}
	}

	// A conversion as numbers: each phrase's reading length and choice.
	std::vector<int> Pack(Text &reading) const {
		std::vector<int> out;
		reading.clear();
		for (const Segment &s : phrases) { reading += s.reading; out.push_back((int)s.reading.size()); out.push_back(s.choice); }
		return out;
	}
	// Restored fields index the tables above. Without its dictionary a conversion goes back to kana.
	void Restore(const Text &reading, const std::vector<int> &packed) {
		if ((int)mode < 0 || mode >= Mode::Count) mode = Mode::Latin;
		if (language < 0 || language >= LANGUAGES) language = ENGLISH;
		if (system < 0 || system >= LANGUAGES) system = ENGLISH;
		selected = std::clamp(selected, 0, (int)Keys().size() - 1);
		cursor = std::clamp(cursor, 0, (int)text.size());
		start = std::clamp(start, 0, cursor);
		pendingSize = std::clamp(pendingSize, 0, cursor);
		if (!cursor) pending = composing = false;
		phrases.clear();
		if (reading.empty()) { listing = false; return; }
		size_t at = 0;
		for (size_t i = 0; dictionary && i + 1 < packed.size() && at < reading.size(); i += 2) {
			phrases.push_back(Convert(*dictionary, reading.substr(at, std::max(packed[i], 1)), mask));
			phrases.back().choice = std::clamp(packed[i + 1], 0, (int)phrases.back().choices.size() - 1);
			at += phrases.back().reading.size();
		}
		if (at < reading.size()) { phrases.clear(); listing = false; Replace(reading); }
	}

private:
	void Home() { selected = FullPage(mode) ? 36 : 9; }
	void Settle() {
		start = cursor;
		pending = composing = listing = false;
		phrases.clear();
	}
	void NextMode() {
		Settle();
		shift = caps = false;
		const bool was = FullPage(mode);
		const std::vector<Mode> modes = Modes();
		const auto at = std::find(modes.begin(), modes.end(), mode);
		mode = at == modes.end() || at + 1 == modes.end() ? modes.front() : at[1];
		if (was != FullPage(mode) && selected > 8) Home();
	}
	void Move(int dx, int dy) {
		pending = false;
		const auto keys = Keys();
		const Key &from = keys[selected];
		const int rows = keys.back().row + 1;
		int row = (from.row + dy + rows) % rows, best = selected, cost = 1 << 30;
		for (int i = 0; i < (int)keys.size(); ++i) {
			if (keys[i].row != row || (dx && i == selected)) continue;
			int distance = std::abs(keys[i].x - from.x);
			// Sideways goes to the next key that way, or wraps to the far end.
			if (dx) distance = (keys[i].x - from.x) * dx > 0 ? distance : 2000 - distance;
			if (distance < cost) { cost = distance; best = i; }
		}
		selected = best;
	}

	// Puts `written` in place of the unsettled text.
	void Replace(const Text &written) {
		text.replace(start, cursor - start, written);
		cursor = start + (int)written.size();
	}
	Text Written() const {
		Text out;
		for (const Segment &s : phrases) out += s.Written();
		return out;
	}
	// Shows the conversion, giving up long forms the field has no room for.
	void Show() {
		const int room = limit - ((int)text.size() - (cursor - start));
		for (Segment &s : phrases) {
			for (int i = 0; i < (int)s.choices.size() && (int)Written().size() > room; ++i)
				if (s.choices[i].size() <= s.reading.size()) s.choice = i;
		}
		Replace(Written());
	}
	void Step(int by) {
		Segment &first = phrases.front();
		const int size = (int)first.choices.size(), room = limit - (int)text.size() + (int)first.Written().size();
		for (int i = 0; i < size; ++i) {
			first.choice = (first.choice + by + size) % size;
			if ((int)first.Written().size() <= room) break;
		}
		Show();
	}
	// Moves the end of the first phrase and converts what follows again.
	void Resize(int by) {
		Text reading;
		Pack(reading);
		const int size = (int)phrases.front().reading.size() + by;
		if (size < 1 || size > (int)reading.size()) return;
		phrases = Phrases(*dictionary, reading.substr(size), mask);
		phrases.insert(phrases.begin(), Convert(*dictionary, reading.substr(0, size), mask));
		listing = false;
		Show();
	}
	// Buttons while a conversion is open. False: settle it and let the button do its usual work.
	bool Choose(Press press) {
		switch (press) {
		case Press::Space: if (listing) Step(1); listing = true; return true;
		case Press::Right: listing = true; Step(1); return true;
		case Press::Left: listing = true; Step(-1); return true;
		case Press::CursorLeft: case Press::Up: Resize(-1); return true;
		case Press::CursorRight: case Press::Down: Resize(1); return true;
		case Press::Push:
			start += (int)phrases.front().Written().size();
			phrases.erase(phrases.begin());
			listing = false;
			if (phrases.empty()) Settle();
			return true;
		case Press::Cancel: case Press::Erase: {
			Text reading;
			Pack(reading);
			phrases.clear();
			listing = false;
			Replace(reading);
			return true;
		}
		case Press::Enter: Settle(); return true;
		case Press::Mode: Settle(); return false;
		}
		return true;
	}

	bool Insert(const Text &entry) {
		if ((int)(text.size() + entry.size()) > limit || !Allowed(mask, entry)) return false;
		text.insert(cursor, entry);
		cursor += (int)entry.size();
		return true;
	}
	void MoveLine(int by) {
		const std::vector<Spot> spots = Spots();
		int best = cursor;
		float distance = 1e9f;
		for (int i = 0; i < (int)spots.size(); ++i) {
			const float d = std::abs(spots[i].x - spots[cursor].x);
			if (spots[i].line == spots[cursor].line + by && d < distance) { distance = d; best = i; }
		}
		cursor = best;
		Settle();
	}
	void Act(Do action, const Texts &cycle = {}) {
		switch (action) {
		case Do::Type: Type(cycle); break;
		case Do::Space:
			if (Convertible()) {
				pending = false;
				phrases = Phrases(*dictionary, text.substr(start, cursor - start), mask);
				Show();
				break;
			}
			Settle();
			Insert(Text(1, WidePage(mode) ? u'\u3000' : u' '));
			Settle();
			break;
		case Do::NewLine: Settle(); if (lines > 1 && !Full()) { text.insert(text.begin() + cursor++, u'\n'); Settle(); } break;
		// Enter settles what is unsettled; with nothing unsettled it finishes. Cancel likewise
		// drops the unsettled part first.
		case Do::Enter: if (start < cursor) { Settle(); break; } result = Result::Changed; done = true; break;
		case Do::Cancel:
			if (start < cursor) { text.erase(start, cursor - start); cursor = start; Settle(); }
			else asking = true;
			break;
		case Do::Help: Settle(); help = true; break;
		// Right first settles the character being chosen, then the rest, and only then moves.
		case Do::CursorRight:
			if (pending) pending = false;
			else if (start < cursor) Settle();
			else if (cursor < (int)text.size()) { ++cursor; Settle(); }
			break;
		case Do::CursorLeft: if (cursor > 0) --cursor; Settle(); break;
		case Do::CursorUp: MoveLine(-1); break;
		case Do::CursorDown: MoveLine(1); break;
		case Do::Erase: {
			pending = false;
			if (!cursor) break;
			const char16_t less = composing ? Hangul::Remove(text[cursor - 1]) : 0;
			if (less) { text[cursor - 1] = less; break; }
			text.erase(text.begin() + --cursor);
			composing = false;
			start = std::min(start, cursor);
			break;
		}
		case Do::Variant:
			pending = false;
			if (cursor) {
				// Skip forms the field does not take.
				char16_t c = text[cursor - 1];
				for (int i = 0; i < 4; ++i) { c = Variant(c); if (Allowed(mask, c)) { text[cursor - 1] = c; break; } }
			}
			break;
		case Do::Shift: shift = !shift; break;
		case Do::Caps: caps = !caps; break;
		}
	}
	void Type(const Texts &cycle) {
		if (cycle.empty()) return;
		if (FullPage(mode)) {
			const char16_t c = cycle[0][0];
			shift = false;
			if (Class(c) == HANGUL && composing && cursor) {
				const Text next = Hangul::Add(text[cursor - 1], c);
				if (next.size() == 2 && Full()) return;
				if (!next.empty()) {
					text.replace(cursor - 1, 1, next);
					cursor += (int)next.size() - 1;
					start = cursor - 1;
					return;
				}
			}
			Settle();
			composing = Insert(cycle[0]) && Class(c) == HANGUL;
			start = cursor - composing;
			return;
		}
		if (pending && pendingKey == selected && pendingSize <= cursor) {
			// Entries too long for what is left of the field are passed over.
			for (size_t i = 0; i < cycle.size(); ++i) {
				pendingStep = (pendingStep + 1) % (int)cycle.size();
				if ((int)(text.size() - pendingSize + cycle[pendingStep].size()) > limit) continue;
				text.replace(cursor - pendingSize, pendingSize, cycle[pendingStep]);
				cursor += (int)cycle[pendingStep].size() - pendingSize;
				pendingSize = (int)cycle[pendingStep].size();
				break;
			}
			if (!Unsettled(mode)) start = cursor;
			return;
		}
		pending = false;
		for (size_t i = 0; i < cycle.size(); ++i) {
			if (!Insert(cycle[i])) continue;
			pending = cycle.size() > 1;
			pendingKey = selected;
			pendingStep = (int)i;
			pendingSize = (int)cycle[i].size();
			break;
		}
		if (!Unsettled(mode)) start = cursor;
	}
};

// What the title reads: `length` counts the buffer's units with the terminator.
// Changed copies the text and always terminates; Cancelled leaves an empty string.
inline Text Output(const Keyboard &keyboard, uint32_t length) {
	Text out = keyboard.result == Result::Changed && length ? keyboard.text.substr(0, length - 1) : u"";
	out += u'\0';
	return out;
}

}  // namespace PspllrOsk
