// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// All shapes are computed here, and all text comes from the title and the strings below. No
// firmware image, font or string is used.
#include "PspllrSave.h"

namespace PspllrSave {

Outcome Step(State &s, const Buttons &b, const Facts &f) {
	Outcome out;
	auto close = [&](uint32_t result) { out.finish = out.hasResult = true; out.result = result; };
	auto begin = [&](Screen screen) { s.screen = screen; out.start = true; };
	switch (s.screen) {
	case Screen::SaveAsk: case Screen::SaveOver: case Screen::LoadAsk: case Screen::DeleteAsk:
		if (b.left && s.yes == 0) s.yes = 1;
		else if (b.right && s.yes == 1) s.yes = 0;
		break;
	default: break;
	}
	const bool no = b.back || (b.enter && s.yes == 0);
	switch (s.screen) {
	case Screen::SaveList:
		if (b.back) close(kCancelled);
		else if (b.enter && f.exists) { s.yes = 0; s.screen = Screen::SaveOver; }
		else if (b.enter) begin(Screen::Saving);
		break;
	case Screen::SaveAsk:
		if (no) close(kCancelled);
		else if (b.enter) begin(Screen::Saving);
		break;
	case Screen::SaveOver:
		if (no && f.mode != SAVE) s.screen = Screen::SaveList;
		else if (no) close(kCancelled);
		else if (b.enter) begin(Screen::Saving);
		break;
	case Screen::SaveFailed:
		if (b.back && f.mode != SAVE) s.screen = Screen::SaveList;
		else if (b.back) close(kCancelled);
		break;
	case Screen::Saved:
		if (b.back) { close(kSuccess); out.keep = true; }
		break;

	case Screen::LoadList:
		if (b.back) close(kCancelled);
		else if (b.enter) begin(Screen::Loading);
		break;
	case Screen::LoadAsk:
		if (no) close(kCancelled);
		else if (b.enter) begin(Screen::Loading);
		break;
	case Screen::LoadFailed:
		// The title already has the reason as its result.
		if (b.back && f.mode != LOAD) s.screen = Screen::LoadList;
		else if (b.back) out.finish = true;
		break;
	case Screen::Loaded:
		if (b.back || b.enter) { close(kSuccess); out.keep = true; }
		break;
	case Screen::LoadNothing:
		if (b.back) close(kLoadNoData);
		break;

	case Screen::DeleteList:
		if (b.back) close(kCancelled);
		else if (b.enter) { s.yes = 0; s.screen = Screen::DeleteAsk; }
		break;
	case Screen::DeleteAsk:
		if (no && (f.mode == LIST_DELETE || f.mode == LIST_ALL_DELETE)) s.screen = Screen::DeleteList;
		else if (no) close(kCancelled);
		else if (b.enter) begin(Screen::Deleting);
		break;
	case Screen::DeleteFailed:
		if (b.back && (f.mode == LIST_DELETE || f.mode == LIST_ALL_DELETE)) s.screen = Screen::DeleteList;
		else if (b.back) out.finish = true;
		break;
	case Screen::Deleted:
		if (!b.back) break;
		if (f.count == 0) s.screen = Screen::DeleteNothing;
		else if (f.mode == LIST_DELETE || f.mode == LIST_ALL_DELETE) {
			s.selected = std::min(s.selected, f.count - 1);
			s.screen = Screen::DeleteList;
		} else close(kSuccess);
		break;
	case Screen::DeleteNothing:
		if (b.back) close(kDeleteNoData);
		break;
	default: break;
	}
	return out;
}

Reason ReasonFor(uint32_t code) {
	switch (code) {
	case 0x80110306: case 0x80110326: return Reason::Damaged;
	case 0x80110301: case 0x80110302: case 0x80110321: case 0x80110341: case 0x80110342: case 0x80110381: case 0x80110382: case 0x801103c1: case 0x801103c2: return Reason::NoStick;
	case 0x80110323: case 0x80110383: return Reason::Full;
	case 0x80110344: case 0x80110384: return Reason::Protected;
	case 0x80110307: case 0x80110327: case 0x80110347: case 0x801103c7: return Reason::NoData;
	default: return Reason::Unknown;
	}
}

namespace {
struct Words {
	const char16_t *save, *load, *remove;
	const char16_t *fresh, *damaged, *nothing;
	const char16_t *askSave, *askOver, *askLoad, *askDelete;
	const char16_t *saving, *loading, *deleting;
	const char16_t *saved, *loaded, *deleted;
	const char16_t *saveFailed, *loadFailed, *deleteFailed;
	const char16_t *reasons[6];
};
// Our own wording, in sceUtility language order. The fonts lack simplified Chinese, so both
// Chinese languages read English.
#define PSPLLR_SAVE_ENGLISH {u"Save", u"Load", u"Delete", u"New data", u"Damaged data", u"No saved data was found.", \
	u"Save your data here?", u"Replace the data saved here?", u"Load this saved data?", u"Delete this saved data?\nIt cannot be brought back.", \
	u"Saving your data...\nPlease keep the Memory Stick in\nand the power on.", u"Loading your data...\nPlease keep the Memory Stick in\nand the power on.", u"Deleting the data...\nPlease keep the Memory Stick in\nand the power on.", \
	u"Your data has been saved.", u"Your data has been loaded.", u"The data has been deleted.", \
	u"The data could not be saved.", u"The data could not be loaded.", u"The data could not be deleted.", \
	{u"", u"The data is damaged.", u"No Memory Stick is inserted.", u"The Memory Stick is full.", u"The Memory Stick is protected.", u"No saved data was found."}}
const Words kWords[LANGUAGES] = {
	{u"セーブ", u"ロード", u"削除", u"新しいデータ", u"壊れているデータ", u"セーブされたデータが見つかりません。",
		u"このデータをセーブしてよろしいですか？", u"前のデータと入れかえてよろしいですか？", u"このデータをロードしてよろしいですか？", u"このデータを消してよろしいですか？\n消したデータは元に戻せません。",
		u"セーブしています…\n電源を切ったり、メモリースティックを\n抜いたりせずにお待ちください。", u"ロードしています…\n電源を切ったり、メモリースティックを\n抜いたりせずにお待ちください。", u"データを消しています…\n電源を切ったり、メモリースティックを\n抜いたりせずにお待ちください。",
		u"セーブが終わりました。", u"ロードが終わりました。", u"データを消しました。",
		u"データをセーブできませんでした。", u"データをロードできませんでした。", u"データを消せませんでした。",
		{u"", u"データが壊れているようです。", u"メモリースティックがありません。", u"メモリースティックに空きがありません。", u"メモリースティックに書き込めません。", u"セーブされたデータが見つかりません。"}},
	PSPLLR_SAVE_ENGLISH,
	{u"Sauvegarder", u"Charger", u"Supprimer", u"Nouvelles données", u"Données illisibles", u"Aucune sauvegarde trouvée.",
		u"Sauvegarder les données ici ?", u"Remplacer la sauvegarde ?", u"Charger cette sauvegarde ?", u"Supprimer cette sauvegarde ?\nCette action est définitive.",
		u"Sauvegarde des données...\nLaissez le Memory Stick inséré\net la console allumée.", u"Chargement des données...\nLaissez le Memory Stick inséré\net la console allumée.", u"Suppression des données...\nLaissez le Memory Stick inséré\net la console allumée.",
		u"Vos données sont sauvegardées.", u"Vos données sont chargées.", u"Les données sont supprimées.",
		u"La sauvegarde a échoué.", u"Le chargement a échoué.", u"La suppression a échoué.",
		{u"", u"Les données sont illisibles.", u"Il n'y a pas de Memory Stick.", u"Le Memory Stick est plein.", u"Le Memory Stick est protégé.", u"Aucune sauvegarde trouvée."}},
	{u"Guardar", u"Cargar", u"Eliminar", u"Datos nuevos", u"Datos corruptos", u"No hay datos guardados.",
		u"¿Guardar los datos aquí?", u"¿Reemplazar los datos?", u"¿Cargar los datos elegidos?", u"¿Eliminar estos datos?\nNo se podrán recuperar.",
		u"Guardando los datos...\nNo saques el Memory Stick\nni apagues la consola.", u"Cargando los datos...\nNo saques el Memory Stick\nni apagues la consola.", u"Eliminando los datos...\nNo saques el Memory Stick\nni apagues la consola.",
		u"Se han guardado los datos.", u"Se han cargado los datos.", u"Se han eliminado los datos.",
		u"No se ha podido guardar.", u"No se ha podido cargar.", u"No se ha podido eliminar.",
		{u"", u"Los datos están corruptos.", u"No hay ningún Memory Stick.", u"El Memory Stick está lleno.", u"El Memory Stick está protegido.", u"No hay datos guardados."}},
	{u"Speichern", u"Laden", u"Löschen", u"Neue Daten", u"Beschädigte Daten", u"Keine Spieldaten gefunden.",
		u"Daten hier speichern?", u"Vorhandene Daten ersetzen?", u"Diese Daten laden?", u"Diese Daten löschen?\nSie sind dann verloren.",
		u"Speichervorgang läuft...\nMemory Stick eingesteckt und\nKonsole eingeschaltet lassen.", u"Ladevorgang läuft...\nMemory Stick eingesteckt und\nKonsole eingeschaltet lassen.", u"Löschvorgang läuft...\nMemory Stick eingesteckt und\nKonsole eingeschaltet lassen.",
		u"Speichern abgeschlossen.", u"Laden abgeschlossen.", u"Löschen abgeschlossen.",
		u"Speichern fehlgeschlagen.", u"Laden fehlgeschlagen.", u"Löschen fehlgeschlagen.",
		{u"", u"Die Daten sind beschädigt.", u"Kein Memory Stick eingelegt.", u"Der Memory Stick ist voll.", u"Der Memory Stick ist geschützt.", u"Keine Spieldaten gefunden."}},
	{u"Salva", u"Carica", u"Elimina", u"Nuovi dati", u"Dati corrotti", u"Nessun dato salvato trovato.",
		u"Salvare i dati qui?", u"Sostituire i dati già salvati?", u"Caricare questi dati?", u"Eliminare questi dati?\nNon si potranno recuperare.",
		u"Salvataggio dei dati...\nLascia il Memory Stick inserito\ne la console accesa.", u"Caricamento dei dati...\nLascia il Memory Stick inserito\ne la console accesa.", u"Eliminazione dei dati...\nLascia il Memory Stick inserito\ne la console accesa.",
		u"I dati sono stati salvati.", u"I dati sono stati caricati.", u"I dati sono stati eliminati.",
		u"Il salvataggio non è riuscito.", u"Il caricamento non è riuscito.", u"L'eliminazione non è riuscita.",
		{u"", u"I dati sono corrotti.", u"Il Memory Stick non è inserito.", u"Il Memory Stick è pieno.", u"Il Memory Stick è protetto.", u"Nessun dato salvato trovato."}},
	{u"Opslaan", u"Laden", u"Verwijderen", u"Nieuwe gegevens", u"Beschadigde gegevens", u"Geen gegevens gevonden.",
		u"Gegevens hier opslaan?", u"De gegevens vervangen?", u"Deze gegevens laden?", u"Deze gegevens verwijderen?\nZe zijn dan voorgoed weg.",
		u"Gegevens worden opgeslagen...\nLaat de Memory Stick zitten\nen de console aan.", u"Gegevens worden geladen...\nLaat de Memory Stick zitten\nen de console aan.", u"Gegevens worden verwijderd...\nLaat de Memory Stick zitten\nen de console aan.",
		u"De gegevens zijn opgeslagen.", u"De gegevens zijn geladen.", u"De gegevens zijn verwijderd.",
		u"Het opslaan is niet gelukt.", u"Het laden is niet gelukt.", u"Het verwijderen is niet gelukt.",
		{u"", u"De gegevens zijn beschadigd.", u"Geen Memory Stick geplaatst.", u"De Memory Stick is vol.", u"De Memory Stick is beveiligd.", u"Geen gegevens gevonden."}},
	{u"Guardar", u"Carregar", u"Eliminar", u"Dados novos", u"Dados danificados", u"Não há dados guardados.",
		u"Guardar os dados aqui?", u"Substituir estes dados?", u"Carregar os dados escolhidos?", u"Eliminar estes dados?\nNão será possível recuperá-los.",
		u"A guardar os dados...\nNão retire o Memory Stick\nnem desligue a consola.", u"A carregar os dados...\nNão retire o Memory Stick\nnem desligue a consola.", u"A eliminar os dados...\nNão retire o Memory Stick\nnem desligue a consola.",
		u"Os dados foram guardados.", u"Os dados foram carregados.", u"Os dados foram eliminados.",
		u"Não foi possível guardar.", u"Não foi possível carregar.", u"Não foi possível eliminar.",
		{u"", u"Os dados estão danificados.", u"Não há Memory Stick inserido.", u"O Memory Stick está cheio.", u"O Memory Stick está protegido.", u"Não há dados guardados."}},
	{u"Сохранение", u"Загрузка", u"Удаление", u"Новые данные", u"Испорченные данные", u"Сохранённых данных нет.",
		u"Сохранить данные здесь?", u"Заменить эти данные?", u"Загрузить выбранные данные?", u"Удалить эти данные?\nВернуть их будет нельзя.",
		u"Данные сохраняются...\nНе вынимайте Memory Stick\nи не выключайте консоль.", u"Данные загружаются...\nНе вынимайте Memory Stick\nи не выключайте консоль.", u"Данные удаляются...\nНе вынимайте Memory Stick\nи не выключайте консоль.",
		u"Данные сохранены.", u"Данные загружены.", u"Данные удалены.",
		u"Не удалось сохранить данные.", u"Не удалось загрузить данные.", u"Не удалось удалить данные.",
		{u"", u"Данные испорчены.", u"Memory Stick не вставлен.", u"На Memory Stick нет места.", u"Memory Stick защищён.", u"Сохранённых данных нет."}},
	{u"저장", u"불러오기", u"삭제", u"새 데이터", u"깨진 데이터", u"저장된 데이터가 없습니다.",
		u"이 데이터를 저장할까요?", u"이전 데이터를 바꿀까요?", u"이 데이터를 불러올까요?", u"이 데이터를 지울까요?\n지운 데이터는 되돌릴 수 없습니다.",
		u"저장하고 있습니다...\n메모리 스틱을 빼거나\n전원을 끄지 마세요.", u"불러오고 있습니다...\n메모리 스틱을 빼거나\n전원을 끄지 마세요.", u"지우고 있습니다...\n메모리 스틱을 빼거나\n전원을 끄지 마세요.",
		u"저장을 마쳤습니다.", u"불러오기를 마쳤습니다.", u"데이터를 지웠습니다.",
		u"데이터를 저장하지 못했습니다.", u"데이터를 불러오지 못했습니다.", u"데이터를 지우지 못했습니다.",
		{u"", u"데이터가 깨져 있습니다.", u"메모리 스틱이 없습니다.", u"메모리 스틱에 빈 공간이 없습니다.", u"메모리 스틱에 쓸 수 없습니다.", u"저장된 데이터가 없습니다."}},
	PSPLLR_SAVE_ENGLISH,
	PSPLLR_SAVE_ENGLISH,
};
#undef PSPLLR_SAVE_ENGLISH

// ---- Pages

constexpr float kIconX = 26, kIconY = 96, kIconW = 144, kIconH = 80;

// The title's icon over black. An entry without one is the plain grey box the donor draws, with our
// own sign on it: a plus, or a warning when it is damaged.
void DrawSlot(const Painter &p, const Slot &slot, float x, float y, float w, float h) {
	if (slot.picture && slot.w > 0 && slot.h > 0) {
		const float scale = std::min(w / slot.w, h / slot.h), pw = std::floor(slot.w * scale + 0.5f), ph = std::floor(slot.h * scale + 0.5f);
		x += std::floor((w - pw) / 2);
		y += std::floor((h - ph) / 2);
		p.Rect(x, y, pw, ph, Rgb(0, 0, 0));
		p.canvas.Picture(slot.picture, x, y, pw, ph, p.Tint(slot.empty ? Rgb(119, 119, 119) : kLight));
		return;
	}
	const float cx = x + w / 2, cy = y + h / 2, k = w / kIconW;
	p.Rect(x, y, w, h, Rgb(0, 0, 0));
	p.Rect(x, y, w, h, Rgb(102, 102, 102, 136));
	if (slot.damaged) {
		p.Mark(Icon::Alert, cx - 17 * k, cy - 16 * k, kLight, false, k);
		return;
	}
	p.Rect(cx - 15 * k, cy - 2.5f * k, 30 * k, 5 * k, kLight);
	p.Rect(cx - 2.5f * k, cy - 15 * k, 5 * k, 12.5f * k, kLight);
	p.Rect(cx - 2.5f * k, cy + 2.5f * k, 5 * k, 12.5f * k, kLight);
}

Text Number(int64_t n) { const std::string s = std::to_string(n); return Text(s.begin(), s.end()); }
Text SizeText(int64_t kilobytes) { return Number(kilobytes) + u" KB"; }

void DrawList(const Painter &p, const State &s, const View &v, const Words &words) {
	for (int i = 0; i < (int)v.slots.size(); ++i) {
		if (i == s.selected) continue;
		const float y = i < s.selected ? kIconY - 13 - 45.0f * (s.selected - i) : kIconY + 48 + 45.0f * (i - s.selected);
		if (y > 272 || y < -45) continue;
		DrawSlot(p, v.slots[i], kIconX + 31.5f, y, 81, 45);
	}
	if (s.selected < 0 || s.selected >= (int)v.slots.size()) return;
	const Slot &slot = v.slots[s.selected];
	p.Glow(kIconX - 2, kIconY - 2, kIconW + 4, kIconH + 4, 8, Rgb(0, 0, 0, 210));
	p.Glow(kIconX, kIconY, kIconW, kIconH, 3, Rgb(255, 255, 255, (int)(110 + 60 * std::sin(v.frame * 0.0698f))));
	DrawSlot(p, slot, kIconX, kIconY, kIconW, kIconH);
	if (slot.empty) { p.Say(words.fresh, 180, 141, 14.5f, At::Left, 290); return; }
	p.Say(slot.damaged ? Text(words.damaged) : v.title, 180, 131.3f, 14.5f, At::Left, 292, slot.damaged ? kLight : Rgb(214, 222, 234));
	p.Rect(180, 135, 300, 1, kLight);
	if (slot.damaged) { p.Say(v.title, 175, 175.7f, 13.6f, At::Left, 297); return; }
	p.Say(DateText(v.date, v.dateOrder, v.twelveHours) + u"  " + SizeText(v.kilobytes), 180, 150.7f, 12.4f, At::Left, 292);
	p.Say(v.saveTitle, 175, 175.7f, 13.6f, At::Left, 297);
	// Five lines of detail; the last one says when there is more.
	const Texts lines = Wrap(p.fonts, v.detail, 12.4f, 297);
	for (int i = 0; i < (int)lines.size() && i < 5; ++i) p.Say(i == 4 && lines.size() > 5 ? Text(u"…") : lines[i], 175, 198 + 14.0f * i, 12.4f, At::Left, 297);
}

void DrawChosen(const Painter &p, const State &s, const View &v) {
	if (s.selected < 0 || s.selected >= (int)v.slots.size()) return;
	p.Glow(kIconX + 5, kIconY + 5, kIconW, kIconH, 4, Rgb(0, 0, 0, 240));
	DrawSlot(p, v.slots[s.selected], kIconX, kIconY, kIconW, kIconH);
	p.Say(v.saveTitle, 5, 212, 13, At::Left, 190);
	p.Say(DateText(v.date, v.dateOrder, v.twelveHours), 5, 229.3f, 13, At::Left, 190);
	p.Say(SizeText(v.kilobytes), 5, 246.4f, 13, At::Left, 190);
}
}  // namespace

const char16_t *ReasonText(Reason reason, int language) { return InLanguage(kWords, language).reasons[(int)reason]; }

Text DateText(const Date &d, int order, bool twelveHours) {
	const Text y = Number(d.year), m = Number(d.month), day = Number(d.day), minute = (d.minute < 10 ? u"0" : u"") + Number(d.minute);
	const Text date = order == 1 ? m + u"/" + day + u"/" + y : order == 2 ? day + u"/" + m + u"/" + y : y + u"/" + m + u"/" + day;
	if (!twelveHours) return date + u"  " + Number(d.hour) + u":" + minute;
	return date + u"  " + Number((d.hour + 11) % 12 + 1) + u":" + minute + (d.hour < 12 ? u" AM" : u" PM");
}

Texts AllWords(int language) {
	const Words &w = InLanguage(kWords, language);
	Texts all = {w.save, w.load, w.remove, w.fresh, w.damaged, w.nothing, w.askSave, w.askOver, w.askLoad, w.askDelete, w.saving, w.loading, w.deleting,
		w.saved, w.loaded, w.deleted, w.saveFailed, w.loadFailed, w.deleteFailed};
	for (const char16_t *reason : w.reasons) all.push_back(reason);
	const Common &c = CommonWords(language);
	all.insert(all.end(), {c.yes, c.no, c.ok, c.enter, c.back});
	return all;
}

void Draw(Canvas &canvas, const Fonts &fonts, const State &s, const View &v) {
	const Painter p{canvas, fonts, v.fade, Rgb(0, 0, 0)};
	const Words &words = InLanguage(kWords, v.language);
	const Common &common = CommonWords(v.language);
	p.Rect(0, 0, 480, 272, Rgb(0, 0, 0, 151));
	if (!fonts.Ready() || s.screen == Screen::None || s.screen >= Screen::Count) return;

	struct Page { const char16_t *heading, *says; bool icon, asks, busy, enter, back, why; };
	const char16_t *const save = words.save, *const load = words.load, *const remove = words.remove;
	const Page pages[(int)Screen::Count] = {
		{},
		{save, nullptr, false, false, false, true, true, false}, {save, words.askSave, true, true, false, true, true, false}, {save, words.askOver, true, true, false, true, true, false},
		{save, words.saving, true, false, true, false, false, false}, {save, words.saved, true, false, false, false, true, false},
		{load, nullptr, false, false, false, true, true, false}, {load, words.askLoad, true, true, false, true, true, false},
		{load, words.loading, true, false, true, false, false, false}, {load, words.loaded, true, false, false, false, true, false}, {load, words.nothing, false, false, false, false, true, false},
		{remove, nullptr, false, false, false, true, true, false}, {remove, words.askDelete, true, true, false, true, true, false},
		{remove, words.deleting, false, false, true, false, false, false}, {remove, words.deleted, false, false, false, false, true, false}, {remove, words.nothing, false, false, false, false, true, false},
		{save, words.saveFailed, true, false, false, false, true, true}, {load, words.loadFailed, true, false, false, false, true, true}, {remove, words.deleteFailed, false, false, false, false, true, true},
	};
	const Page &page = pages[(int)s.screen];
	if (page.says) {
		if (page.icon) DrawChosen(p, s, v);
		Notice notice;
		Text text = page.says;
		if (page.why && v.reason != Reason::Unknown) text = text + u"\n" + words.reasons[(int)v.reason];
		notice.lines = Wrap(fonts, text, kNoticeSize, 256);
		if (page.asks) { notice.answers = {common.yes, common.no}; notice.chosen = s.yes ? 0 : 1; }
		notice.busy = page.busy;
		notice.frame = v.frame;
		DrawNotice(p, notice);
	} else DrawList(p, s, v, words);
	DrawHeading(p, page.heading);
	DrawPrompts(p, v.crossConfirms, page.enter ? common.enter : u"", page.back ? common.back : u"");
}

}  // namespace PspllrSave
