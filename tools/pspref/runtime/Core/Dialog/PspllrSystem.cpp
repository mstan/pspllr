// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// All shapes are computed, and all text comes from the title, the network settings and the strings
// below. No firmware image, font or string is used.
#include "PspllrSystem.h"
#include "PspllrMessage.h"

namespace PspllrSystem {

static constexpr float kWidth = 372;

struct Words {
	const char16_t *network, *signIn;
	const char16_t *wlanOff, *joining, *addressing, *adhoc, *signingIn, *waiting;
	const char16_t *connection, *channel, *automatic;
	const char16_t *page, *noPage, *open;
	const char16_t *installing, *cancel;
};
static const Words &WordsFor(int language) {
	static const Words english = {u"Network", u"Sign-in",
		u"No connection: WLAN is off.", u"Joining the access point.\nOne moment, please.", u"Getting an IP address.\nOne moment, please.", u"Linking up with nearby players.\nOne moment, please.", u"Signing you in.\nOne moment, please.", u"One moment, please.",
		u"Connection", u"Channel", u"automatic",
		u"The game would like to show this web page:", u"The game would like to show a web page but did not say which.", u"Open in browser",
		u"Installing the data", u"Cancel"};
	static const Words words[LANGUAGES] = {
		{u"ネットワーク", u"サインイン",
			u"WLANがオフのため、つながりませんでした。", u"アクセスポイントにつないでいます。\nそのままお待ちください。", u"IPアドレスをもらっています。\nそのままお待ちください。", u"近くのプレイヤーとつないでいます。\nそのままお待ちください。", u"サインインの途中です。\nそのままお待ちください。", u"そのままお待ちください。",
			u"接続", u"チャンネル", u"おまかせ",
			u"ゲームが次のウェブページを開こうとしています。", u"ゲームがウェブページを開こうとしましたが、行き先がありません。", u"ブラウザーで開く",
			u"データを入れています", u"やめる"},
		english,
		{u"Réseau", u"Connexion au compte",
			u"Pas de connexion : le WLAN est coupé.", u"Liaison avec le point d’accès.\nUn instant, s’il vous plaît.", u"Demande d’une adresse IP.\nUn instant, s’il vous plaît.", u"Liaison avec les joueurs proches.\nUn instant, s’il vous plaît.", u"Ouverture de votre compte.\nUn instant, s’il vous plaît.", u"Un instant, s’il vous plaît.",
			u"Liaison", u"Canal", u"automatique",
			u"Le jeu voudrait montrer cette page web :", u"Le jeu voudrait montrer une page web, sans dire laquelle.", u"Ouvrir dans le navigateur",
			u"Installation des données du jeu", u"Annuler"},
		{u"Red", u"Acceso a la cuenta",
			u"Sin conexión: la WLAN está apagada.", u"Uniéndose al punto de acceso.\nUn momento, por favor.", u"Pidiendo una dirección IP.\nUn momento, por favor.", u"Enlazando con los jugadores cercanos.\nUn momento, por favor.", u"Entrando en tu cuenta.\nUn momento, por favor.", u"Un momento, por favor.",
			u"Conexión", u"Canal", u"automático",
			u"El juego quiere mostrar esta página web:", u"El juego quiere mostrar una página web, pero no dice cuál.", u"Abrir en el navegador",
			u"Instalando los datos del juego", u"Cancelar"},
		{u"Netzwerk", u"Anmeldung",
			u"Keine Verbindung: WLAN ist aus.", u"Verbindung mit dem Zugangspunkt.\nEinen Moment bitte.", u"Eine IP-Adresse wird geholt.\nEinen Moment bitte.", u"Verbindung mit Mitspielern in der Nähe.\nEinen Moment bitte.", u"Du wirst angemeldet.\nEinen Moment bitte.", u"Einen Moment bitte.",
			u"Verbindung", u"Kanal", u"automatisch",
			u"Das Spiel möchte diese Webseite zeigen:", u"Das Spiel möchte eine Webseite zeigen, nennt aber keine Adresse.", u"Im Browser öffnen",
			u"Die Spieldaten werden installiert", u"Abbrechen"},
		{u"Rete", u"Accesso all’account",
			u"Nessuna connessione: la WLAN è spenta.", u"Collegamento al punto di accesso.\nUn momento, per favore.", u"Richiesta di un indirizzo IP.\nUn momento, per favore.", u"Collegamento con i giocatori vicini.\nUn momento, per favore.", u"Accesso al tuo account.\nUn momento, per favore.", u"Un momento, per favore.",
			u"Collegamento", u"Canale", u"automatico",
			u"Il gioco vorrebbe mostrare questa pagina web:", u"Il gioco vorrebbe mostrare una pagina web, ma non dice quale.", u"Apri nel browser",
			u"Installazione dei dati del gioco", u"Annulla"},
		{u"Netwerk", u"Aanmelding",
			u"Geen verbinding: WLAN staat uit.", u"Het toegangspunt wordt gezocht.\nEen ogenblik.", u"Er wordt een IP-adres gevraagd.\nEen ogenblik.", u"Verbinding met spelers in de buurt.\nEen ogenblik.", u"Je wordt aangemeld.\nEen ogenblik.", u"Een ogenblik.",
			u"Verbinding", u"Kanaal", u"automatisch",
			u"Het spel wil deze webpagina tonen:", u"Het spel wil een webpagina tonen, maar zegt niet welke.", u"Openen in browser",
			u"De speldata worden geïnstalleerd", u"Annuleren"},
		{u"Rede", u"Entrada na conta",
			u"Sem ligação: a WLAN está desligada.", u"A ligar ao ponto de acesso.\nUm momento, por favor.", u"A pedir um endereço IP.\nUm momento, por favor.", u"A ligar aos jogadores próximos.\nUm momento, por favor.", u"A entrar na tua conta.\nUm momento, por favor.", u"Um momento, por favor.",
			u"Ligação", u"Canal", u"automático",
			u"O jogo quer mostrar esta página web:", u"O jogo quer mostrar uma página web, mas não diz qual.", u"Abrir no navegador",
			u"A instalar os dados do jogo", u"Cancelar"},
		{u"Сеть", u"Вход",
			u"Нет связи: WLAN выключена.", u"Подключаемся к точке доступа.\nОдну минуту.", u"Запрашиваем IP-адрес.\nОдну минуту.", u"Подключаемся к игрокам поблизости.\nОдну минуту.", u"Входим в учётную запись.\nОдну минуту.", u"Одну минуту.",
			u"Подключение", u"Канал", u"автоматически",
			u"Игра хочет показать эту веб-страницу:", u"Игра хочет показать веб-страницу, но не назвала адрес.", u"Открыть в браузере",
			u"Устанавливаем данные игры", u"Отмена"},
		{u"네트워크", u"로그인",
			u"WLAN이 꺼져 있어 연결하지 못했습니다.", u"액세스 포인트에 연결하고 있습니다.\n잠시만요.", u"IP 주소를 받고 있습니다.\n잠시만요.", u"가까운 플레이어와 연결하고 있습니다.\n잠시만요.", u"로그인하고 있습니다.\n잠시만요.", u"잠시만요.",
			u"연결", u"채널", u"자동",
			u"게임이 이 웹 페이지를 열려고 합니다.", u"게임이 웹 페이지를 열려고 하지만 주소가 없습니다.", u"브라우저로 열기",
			u"데이터를 설치하고 있습니다", u"취소"},
		// The fonts lack simplified Chinese; both Chinese languages read English.
		english, english,
	};
	return InLanguage(words, language);
}

Texts AllWords(int language) {
	const Words &w = WordsFor(language);
	return {w.network, w.signIn, w.wlanOff, w.joining, w.addressing, w.adhoc, w.signingIn, w.waiting, w.connection, w.channel, w.automatic, w.page, w.noPage, w.open, w.installing, w.cancel};
}

static Text Said(const View &v) {
	const Words &w = WordsFor(v.language);
	// A name and its value on a line of their own, below what is happening.
	auto row = [](const Text &name, const Text &value) { return value.empty() ? Text() : u"\n" + name + u": " + value; };
	auto connection = [&]() {
		const Text rows = row(w.connection, v.connection) + row(u"SSID", v.ssid);
		return rows.empty() ? rows : u"\n" + rows;
	};
	switch (v.screen) {
	case Screen::WlanOff: return w.wlanOff;
	case Screen::Joining: return w.joining + connection();
	case Screen::Addressing: return w.addressing + connection();
	case Screen::Adhoc: {
		const std::string number = std::to_string(v.channel);
		return w.adhoc + (u"\n" + row(w.channel, v.channel > 0 ? Text(number.begin(), number.end()) : Text(w.automatic)));
	}
	case Screen::NetworkFailed: return PspllrMessage::ErrorText(v.code, v.language);
	case Screen::SigningIn: return w.signingIn;
	case Screen::WebPage: return w.page + (u"\n\n" + v.page);
	case Screen::NoWebPage: return w.noPage;
	case Screen::Installing: return w.installing;
	default: return w.waiting;
	}
}

int LastFirst(const Fonts &fonts, const View &view) { return !fonts.Ready() ? 0 : std::max(0, (int)Wrap(fonts, Said(view), kNoticeSize, kWidth).size() - kVisible); }

// Over the title's own screen, which stays visible.
static void DrawInstalling(const Painter &p, const View &v) {
	constexpr float kLeft = 50, kTop = 131, kLong = 380, kHigh = 10;
	p.Rect(0, 0, 480, 272, Rgb(0, 0, 0, 32));
	p.Rect(kLeft - 3, kTop - 3, kLong + 6, kHigh + 6, Rgb(0, 0, 0, 90));
	p.Rect(kLeft, kTop, kLong, kHigh, Rgb(112, 112, 112));
	p.Rect(kLeft, kTop, kLong * std::clamp(v.percent, 0, 100) / 100, kHigh, Rgb(224, 224, 224));
	if (p.fonts.Ready()) p.Say(Said(v), 240, kTop + kHigh + 22, kNoticeSize, At::Center, kLong);
}

void Draw(Canvas &canvas, const Fonts &fonts, const View &v) {
	const Painter p{canvas, fonts, v.fade, Rgb(0, 0, 0)};
	if (v.screen == Screen::Installing) return DrawInstalling(p, v);
	p.Rect(0, 0, 480, 272, Rgb(172, 178, 200, 192));
	if (!fonts.Ready()) return;
	const Words &w = WordsFor(v.language);
	const Common &common = CommonWords(v.language);
	const bool web = v.screen == Screen::WebPage || v.screen == Screen::NoWebPage, sign = v.screen == Screen::SigningIn || v.screen == Screen::Waiting;
	if (!web) DrawHeading(p, sign ? w.signIn : w.network);
	Notice notice;
	notice.left = 40;
	notice.right = 440;
	notice.lines = Wrap(fonts, Said(v), kNoticeSize, kWidth);
	notice.visible = kVisible;
	notice.first = v.first;
	notice.busy = !web && v.screen != Screen::WlanOff && v.screen != Screen::NetworkFailed;
	notice.frame = v.frame;
	DrawNotice(p, notice);
	// Cross opens a page and circle leaves, whichever of them the title confirms with.
	if (web) {
		if (v.opens) { p.Show(Icon::BoldCross, 182.5f, 254.5f); p.Say(w.open, 198.5f, 265.6f, 12.4f, At::Left, 120); }
		p.Show(Icon::BoldCircle, 326.5f, 254.5f);
		p.Say(common.back, 342.3f, 265.6f, 12.4f, At::Left, 130);
	}
	else if (v.screen == Screen::NetworkFailed) DrawPrompts(p, v.crossConfirms, Text(), common.back);
	else if (v.screen != Screen::Adhoc || v.leave) DrawPrompts(p, v.crossConfirms, Text(), w.cancel);
}

}  // namespace PspllrSystem
