#ifndef ACWW_VITA_MENU_I18N_H
#define ACWW_VITA_MENU_I18N_H

#include "vita_config.h"

typedef struct VitaMenuStrings {
    /* HUD badges */
    const char *museum_in;
    const char *museum_missing;
    const char *phone_hint;

    /* Live-preview Look bar */
    const char *look_bar_title;
    const char *look_bar_hint;

    /* Tabs & headers (TAB_STANDARD, TAB_QOL, TAB_LOOK, TAB_DATETIME) */
    const char *tabs[4];
    const char *headers[4];

    /* Common values */
    const char *on;
    const char *off;
    const char *msaa_2x;
    const char *msaa_off;
    const char *ctrl_classic;
    const char *game_langs[5]; /* ENG, FRN, GER, ITA, SPN */

    /* Standard tab */
    const char *std_rows[11];
    const char *std_note_both_restart;
    const char *std_note_msaa_restart;
    const char *std_note_lang_restart;
    const char *std_note_pal;
    const char *std_note_dual;
    const char *std_note_us;
    const char *std_controls;

    /* QoL tab */
    const char *qol_rows[11];
    const char *qol_notes[11];
    const char *qol_note_museum_bulk_classic;
    const char *qol_controls;

    /* Look tab */
    const char *look_boy;
    const char *look_girl;
    const char *look_tan;
    const char *look_shoes;
    const char *look_socks;
    const char *look_shoe_names[12];
    const char *look_sock_names[11];
    const char *look_tan_level_fmt;
    const char *look_cur_boy_fmt;
    const char *look_cur_girl_fmt;
    const char *look_no_player;
    const char *look_tip1;
    const char *look_tip2;
    const char *look_note_no_player;
    const char *look_note_ingame;
    const char *look_controls;

    /* Date & Time tab */
    const char *wdays[7];
    const char *dt_ingame_fmt;
    const char *dt_ingame_unknown;
    const char *dt_sys_fmt;
    const char *dt_sys_unknown;
    const char *dt_mode_sys;
    const char *dt_mode_off;
    const char *dt_rows[7];
    const char *dt_note_not_title;
    const char *dt_note_title;
    const char *dt_controls_not_title;
    const char *dt_controls_title;
} VitaMenuStrings;

static const char *const kMenuLangNames[VITA_MENU_LANG_COUNT] = {
    "Deutsch",
    "English",
    "Français",
    "Italiano",
    "Español"
};

static const VitaMenuStrings kMenuStr[VITA_MENU_LANG_COUNT] = {
    /* VITA_MENU_LANG_DE (0) */
    {
        .museum_in = "Im Museum",
        .museum_missing = "Fehlt im Museum",
        .phone_hint = "[Viereck] Aussehen ändern",

        .look_bar_title = "Aussehen (Live-Vorschau)",
        .look_bar_hint = "X: OK   O: Zurück",

        .tabs = { "Standard", "QoL", "Aussehen", "Datum & Zeit" },
        .headers = {
            "ACWW Vita-Port  -  Standard",
            "ACWW Vita-Port  -  QoL-Features",
            "ACWW Vita-Port  -  Aussehen",
            "ACWW Vita-Port  -  Datum & Zeit"
        },

        .on = "AN",
        .off = "AUS",
        .msaa_2x = "2x (Leicht)",
        .msaa_off = "AUS",
        .ctrl_classic = "Klassisch (DS)",
        .game_langs = {
            "Englisch (ENG)", "Französisch (FRN)", "Deutsch (GER)",
            "Italienisch (ITA)", "Spanisch (SPN)"
        },

        .std_rows = {
            "Anzeigemodus",
            "Steuerung",
            "Sky-Kamera Pivot anheben",
            "Rechter Stick Y invert.",
            "60-FPS-Interpolation",
            "Kantenglättung (MSAA)*",
            "FPS-Anzeige",
            "Menü-Sprache",
            "Spielsprache*",
            "[ Speichern & Schließen ]",
            "[ Standardwerte laden ]"
        },
        .std_note_both_restart = "*Sprache & MSAA geändert - bitte neu starten!",
        .std_note_msaa_restart = "*MSAA geändert - bitte Spiel neu starten!",
        .std_note_lang_restart = "*Sprache geändert - bitte Spiel neu starten!",
        .std_note_pal = "*PAL-ROM / MSAA* - Wechsel erst nach Neustart",
        .std_note_dual = "*US + lang.nds / MSAA* - Wechsel erst nach Neustart",
        .std_note_us = "*US-ROM (nur EN) / MSAA* - Neustart nach Wechsel",
        .std_controls = "L/R: Tab   D-Pad: Wählen/Ändern   X: OK   O/Select: Schließen",

        .qol_rows = {
            "Design-Editor: Stick-Zoom & Buttons",
            "Möbel draußen aufstellen",
            "Schleuder öffnet Sky-Cam",
            "Museums-Hinweis im Inventar",
            "Bäume mit Werkzeug schütteln",
            "Nookingtons Solo & Sale (1 Bew.)",
            "Eugen: Mehrfach-Spenden/Fossilien",
            "Kein Mr. Resetti",
            "Sterni-Beutel kombinieren",
            "Affen-Bewohner freischalten",
            "Transparente Design-Farben"
        },
        .qol_notes = {
            "R-Stick: Zoom | L/R: Farbe | Viereck: Werkzeug | Dreieck: Leiste",
            "Abgelegte Möbel stehen draußen in 3D (Sitzen, Lampen, B: aufheben)",
            "Schleuder zeigt beim Schuss den Himmel, bis die Animation endet",
            "Kleines Abzeichen: schon im Museum? (liest nur den Spielstand)",
            "Angel & Kescher (wenn kein Insekt nah) schütteln Bäume mit A",
            "Nookingtons ohne Besucher + Nook-Sales ab 1 Bewohner (Save-sicher)",
            "In Eugens Auswahl Viereck drücken, um mehrere Slots zu markieren",
            "Überspringt Mr. Resetti & Reset-Zähler ohne Speichern",
            "Aufgehobene Sterni-Beutel stapeln (Vanilla-IDs, bis 99.000)",
            "Die 6 Event-Affen können regulär einziehen (100% Vanilla-Save)",
            "L/R wählt transparent (Farbe 0; nach Szenenwechsel; DS: schwarz)"
        },
        .qol_note_museum_bulk_classic = "In Eugens Auswahl Dreieck drücken, um mehrere Slots zu markieren",
        .qol_controls = "L/R: Tab   D-Pad: Wählen/Ändern   X: OK   O/Select: Schließen",

        .look_boy = "Gesicht (Junge)",
        .look_girl = "Gesicht (Mädchen)",
        .look_tan = "Bräunungsstufe",
        .look_shoes = "Schuhe",
        .look_socks = "Socken",
        .look_shoe_names = {
            "Standard", "Rot", "Schwarz", "Braun", "Weiß", "Grün",
            "Gelb", "Rosa", "Lila", "Marine", "Orange", "Blau"
        },
        .look_sock_names = {
            "Standard", "Schwarz", "Grau", "Rot", "Marine", "Rosa",
            "Gelb", "Grün", "Braun", "Lila", "Hellblau"
        },
        .look_tan_level_fmt = "Stufe %d",
        .look_cur_boy_fmt = "Aktuell: Junge #%d   |   Bräunungsstufe %d / 7",
        .look_cur_girl_fmt = "Aktuell: Mädchen #%d   |   Bräunungsstufe %d / 7",
        .look_no_player = "Kein aktiver Spieler geladen (im Spiel öffnen)",
        .look_tip1 = "Tipp: X öffnet eine kleine Live-Leiste ganz unten.",
        .look_tip2 = "Sieh Gesicht, Bräune, Schuhe & Socken direkt an deiner Figur!",
        .look_note_no_player = "Nur im Spiel verfügbar (nicht im Titelbildschirm)",
        .look_note_ingame = "X: Live-Leiste unten öffnen   D-Pad: Ändern   Speichert im .sav",
        .look_controls = "L/R: Tab   D-Pad: Ändern   X: Live-Leiste   O/Select: Schließen",

        .wdays = { "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa" },
        .dt_ingame_fmt = "Ingame: %04d-%02d-%02d (%s) %02d:%02d:%02d  [%s]",
        .dt_ingame_unknown = "Ingame: unbekannt",
        .dt_sys_fmt = "Vita-Systemzeit: %04d-%02d-%02d %02d:%02d:%02d",
        .dt_sys_unknown = "Vita-Systemzeit: unbekannt",
        .dt_mode_sys = "System",
        .dt_mode_off = "Offset",
        .dt_rows = {
            "Jahr",
            "Monat",
            "Tag",
            "Stunde",
            "Minute",
            "[ Anwenden & Neustarten ]",
            "[ Auf Vita-Systemzeit zurücksetzen ]"
        },
        .dt_note_not_title = "Nur im Titelbildschirm (erst im Spiel speichern & beenden)",
        .dt_note_title = "Startet im Title Screen sauber neu (100% Vanilla-.sav)",
        .dt_controls_not_title = "L/R: Tab   O/Select: Schließen",
        .dt_controls_title = "L/R: Tab   D-Pad: Ändern   Viereck/Dreieck: Schnell   X: OK"
    },

    /* VITA_MENU_LANG_EN (1) */
    {
        .museum_in = "In museum",
        .museum_missing = "Not in museum",
        .phone_hint = "[Square] Change Look",

        .look_bar_title = "Look (Live Preview)",
        .look_bar_hint = "X: Apply   O: Revert",

        .tabs = { "Standard", "QoL", "Look", "Time & Date" },
        .headers = {
            "ACWW Vita Port  -  Standard",
            "ACWW Vita Port  -  QoL Features",
            "ACWW Vita Port  -  Look",
            "ACWW Vita Port  -  Time & Date"
        },

        .on = "ON",
        .off = "OFF",
        .msaa_2x = "2x (Light)",
        .msaa_off = "OFF",
        .ctrl_classic = "Classic (DS)",
        .game_langs = {
            "English (ENG)", "French (FRN)", "German (GER)",
            "Italian (ITA)", "Spanish (SPN)"
        },

        .std_rows = {
            "Display Mode",
            "Controls",
            "Sky Camera Pivot Lift",
            "Invert Right Stick Y",
            "60 FPS Interpolation",
            "Anti-Aliasing (MSAA)*",
            "FPS Overlay",
            "Menu Language",
            "Game Language*",
            "[ Save & Close ]",
            "[ Reset Defaults ]"
        },
        .std_note_both_restart = "*Language & MSAA changed - please restart!",
        .std_note_msaa_restart = "*MSAA changed - please restart the game!",
        .std_note_lang_restart = "*Language changed - please restart the game!",
        .std_note_pal = "*PAL ROM / MSAA* - restart required after change",
        .std_note_dual = "*US + lang.nds / MSAA* - restart required after change",
        .std_note_us = "*US ROM (EN only) / MSAA* - restart after change",
        .std_controls = "L/R: Tab   D-Pad: Select/Change   X: OK   O/Select: Close",

        .qol_rows = {
            "Design Editor: Stick Zoom & Buttons",
            "Furniture Outdoors",
            "Slingshot Opens Sky Cam",
            "Museum Hint in Pockets",
            "Shake Trees with Tools",
            "Nookington's Solo & Sales",
            "Blathers: Multi-Donate/Assess",
            "No Mr. Resetti",
            "Combine Bell Bags",
            "Unlock Monkey Villagers",
            "Transparent Pattern Color"
        },
        .qol_notes = {
            "R-Stick: Zoom | L/R: Color | Square: Tool | Triangle: Toolbar",
            "Dropped furniture stands outdoors in 3D (sit, lamps, B: pick up)",
            "Slingshot shows the sky until the shot animation ends",
            "Small badge: already in museum? (read-only, save untouched)",
            "Rod & Net (when no bug is near) shake trees with A",
            "Nookington's without visitor + Nook sales with 1 resident",
            "Press Square in Blathers' picker to mark multiple slots",
            "Skips Resetti & reset counter after quitting without saving",
            "Picked-up Bell bags combine in pockets (vanilla IDs, up to 99k)",
            "Allows the 6 event monkeys to move in (100% vanilla save)",
            "L/R selects transparent color 0 (next scene load; black on DS)"
        },
        .qol_note_museum_bulk_classic = "Press Triangle in Blathers' picker to mark multiple slots",
        .qol_controls = "L/R: Tab   D-Pad: Select/Change   X: OK   O/Select: Close",

        .look_boy = "Face (Boy)",
        .look_girl = "Face (Girl)",
        .look_tan = "Tan Level",
        .look_shoes = "Shoes",
        .look_socks = "Socks",
        .look_shoe_names = {
            "Default", "Red", "Black", "Brown", "White", "Green",
            "Yellow", "Pink", "Purple", "Navy", "Orange", "Blue"
        },
        .look_sock_names = {
            "Default", "Black", "Grey", "Red", "Navy", "Pink",
            "Yellow", "Green", "Brown", "Purple", "Sky Blue"
        },
        .look_tan_level_fmt = "Level %d",
        .look_cur_boy_fmt = "Current: Boy #%d   |   Tan Level %d / 7",
        .look_cur_girl_fmt = "Current: Girl #%d   |   Tan Level %d / 7",
        .look_no_player = "No active player loaded (open in-game)",
        .look_tip1 = "Tip: Press X to shrink to a compact live bar at the bottom.",
        .look_tip2 = "See face, tan, shoes & socks live on your character!",
        .look_note_no_player = "Available in-game only (not on Title Screen)",
        .look_note_ingame = "X: Open bottom live bar   D-Pad: Adjust   Saved in .sav",
        .look_controls = "L/R: Tab   D-Pad: Adjust   X: Live Bar   O/Select: Close",

        .wdays = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" },
        .dt_ingame_fmt = "In-Game: %04d-%02d-%02d (%s) %02d:%02d:%02d  [%s]",
        .dt_ingame_unknown = "In-Game: unknown",
        .dt_sys_fmt = "Vita System Time: %04d-%02d-%02d %02d:%02d:%02d",
        .dt_sys_unknown = "Vita System Time: unknown",
        .dt_mode_sys = "System",
        .dt_mode_off = "Offset",
        .dt_rows = {
            "Year",
            "Month",
            "Day",
            "Hour",
            "Minute",
            "[ Apply & Restart ]",
            "[ Reset to Vita System Time ]"
        },
        .dt_note_not_title = "Title Screen only (save & quit to Title Screen first)",
        .dt_note_title = "Cleanly restarts from Title Screen (100% vanilla .sav)",
        .dt_controls_not_title = "L/R: Tab   O/Select: Close",
        .dt_controls_title = "L/R: Tab   D-Pad: Adjust   Square/Triangle: Fast   X: OK"
    },

    /* VITA_MENU_LANG_FR (2) */
    {
        .museum_in = "Au musée",
        .museum_missing = "Pas au musée",
        .phone_hint = "[Carré] Changer d'apparence",

        .look_bar_title = "Apparence (Aperçu direct)",
        .look_bar_hint = "X: OK   O: Annuler",

        .tabs = { "Standard", "QoL", "Apparence", "Date & Heure" },
        .headers = {
            "ACWW Vita Port  -  Standard",
            "ACWW Vita Port  -  Fonctions QoL",
            "ACWW Vita Port  -  Apparence",
            "ACWW Vita Port  -  Date & Heure"
        },

        .on = "OUI",
        .off = "NON",
        .msaa_2x = "2x (Léger)",
        .msaa_off = "NON",
        .ctrl_classic = "Classique (DS)",
        .game_langs = {
            "Anglais (ENG)", "Français (FRN)", "Allemand (GER)",
            "Italien (ITA)", "Espagnol (SPN)"
        },

        .std_rows = {
            "Mode d'affichage",
            "Commandes",
            "Relever la caméra du ciel",
            "Inverser stick droit Y",
            "Interpolation 60 IPS",
            "Anticrénelage (MSAA)*",
            "Afficher les IPS",
            "Langue du menu",
            "Langue du jeu*",
            "[ Enregistrer & Fermer ]",
            "[ Réinitialiser ]"
        },
        .std_note_both_restart = "*Langue & MSAA modifiés - redémarrez le jeu !",
        .std_note_msaa_restart = "*MSAA modifié - veuillez redémarrer le jeu !",
        .std_note_lang_restart = "*Langue modifiée - veuillez redémarrer le jeu !",
        .std_note_pal = "*ROM PAL / MSAA* - redémarrage requis",
        .std_note_dual = "*US + lang.nds / MSAA* - redémarrage requis",
        .std_note_us = "*ROM US (EN seul) / MSAA* - redémarrage requis",
        .std_controls = "L/R: Onglet   Croix: Choisir   X: OK   O/Select: Fermer",

        .qol_rows = {
            "Éditeur motifs: Zoom & Boutons",
            "Meubles à l'extérieur",
            "Lance-pierre: vue du ciel",
            "Indice musée dans les poches",
            "Secouer arbres avec outils",
            "HyperNook solo & soldes (1 hab.)",
            "Thibou: dons/fossiles multiples",
            "Sans M. Resetti",
            "Cumuler les sacs de Clochettes",
            "Débloquer les singes",
            "Couleur de motif transparente"
        },
        .qol_notes = {
            "Stick D: Zoom | L/R: Couleur | Carré: Outil | Triangle: Barre",
            "Meubles posés dehors en 3D (asseoir, lampes, B: ramasser)",
            "Le lance-pierre montre le ciel jusqu'à la fin du tir",
            "Petit badge: déjà au musée ? (lecture seule, sans risque)",
            "Canne & filet (sans insecte proche) secouent avec A",
            "HyperNook sans visiteur + soldes Nook dès 1 habitant",
            "Appuyez sur Carré chez Thibou pour marquer plusieurs objets",
            "Ignore M. Resetti et le compteur après un reset",
            "Cumule les sacs ramassés (IDs d'origine, jusqu'à 99 000)",
            "Les 6 singes peuvent emménager (sauvegarde 100% vanilla)",
            "L/R choisit transparent (couleur 0; chargement; DS: noir)"
        },
        .qol_note_museum_bulk_classic = "Appuyez sur Triangle chez Thibou pour plusieurs objets",
        .qol_controls = "L/R: Onglet   Croix: Choisir   X: OK   O/Select: Fermer",

        .look_boy = "Visage (Garçon)",
        .look_girl = "Visage (Fille)",
        .look_tan = "Bronzage",
        .look_shoes = "Chaussures",
        .look_socks = "Chaussettes",
        .look_shoe_names = {
            "Défaut", "Rouge", "Noir", "Marron", "Blanc", "Vert",
            "Jaune", "Rose", "Violet", "Marine", "Orange", "Bleu"
        },
        .look_sock_names = {
            "Défaut", "Noir", "Gris", "Rouge", "Marine", "Rose",
            "Jaune", "Vert", "Marron", "Violet", "Bleu ciel"
        },
        .look_tan_level_fmt = "Niveau %d",
        .look_cur_boy_fmt = "Actuel: Garçon #%d   |   Bronzage %d / 7",
        .look_cur_girl_fmt = "Actuel: Fille #%d   |   Bronzage %d / 7",
        .look_no_player = "Aucun joueur actif (ouvrir en jeu)",
        .look_tip1 = "Astuce: X ouvre une petite barre en bas de l'écran.",
        .look_tip2 = "Voyez visage, bronzage, chaussures & chaussettes en direct !",
        .look_note_no_player = "Disponible en jeu uniquement (pas à l'écran titre)",
        .look_note_ingame = "X: Barre en bas   Croix: Régler   Enregistré dans .sav",
        .look_controls = "L/R: Onglet   Croix: Régler   X: Aperçu   O/Select: Fermer",

        .wdays = { "Dim", "Lun", "Mar", "Mer", "Jeu", "Ven", "Sam" },
        .dt_ingame_fmt = "En jeu: %04d-%02d-%02d (%s) %02d:%02d:%02d  [%s]",
        .dt_ingame_unknown = "En jeu: inconnu",
        .dt_sys_fmt = "Heure Vita: %04d-%02d-%02d %02d:%02d:%02d",
        .dt_sys_unknown = "Heure Vita: inconnue",
        .dt_mode_sys = "Système",
        .dt_mode_off = "Décal.",
        .dt_rows = {
            "Année",
            "Mois",
            "Jour",
            "Heure",
            "Minute",
            "[ Appliquer & Redémarrer ]",
            "[ Réinitialiser heure Vita ]"
        },
        .dt_note_not_title = "Écran titre seulement (sauvegardez et quittez d'abord)",
        .dt_note_title = "Redémarre proprement à l'écran titre (100% vanilla)",
        .dt_controls_not_title = "L/R: Onglet   O/Select: Fermer",
        .dt_controls_title = "L/R: Onglet   Croix: Régler   Carré/Triangle: Rapide   X: OK"
    },

    /* VITA_MENU_LANG_IT (3) */
    {
        .museum_in = "Al museo",
        .museum_missing = "Non al museo",
        .phone_hint = "[Quadrato] Cambia aspetto",

        .look_bar_title = "Aspetto (Anteprima)",
        .look_bar_hint = "X: Applica   O: Annulla",

        .tabs = { "Standard", "QoL", "Aspetto", "Data e Ora" },
        .headers = {
            "ACWW Vita Port  -  Standard",
            "ACWW Vita Port  -  Funzioni QoL",
            "ACWW Vita Port  -  Aspetto",
            "ACWW Vita Port  -  Data e Ora"
        },

        .on = "SÌ",
        .off = "NO",
        .msaa_2x = "2x (Leggero)",
        .msaa_off = "NO",
        .ctrl_classic = "Classico (DS)",
        .game_langs = {
            "Inglese (ENG)", "Francese (FRN)", "Tedesco (GER)",
            "Italiano (ITA)", "Spagnolo (SPN)"
        },

        .std_rows = {
            "Modalità schermo",
            "Comandi",
            "Alza pivot camera cielo",
            "Inverti stick destro Y",
            "Interpolazione 60 FPS",
            "Anti-Aliasing (MSAA)*",
            "Mostra FPS",
            "Lingua menu",
            "Lingua gioco*",
            "[ Salva e Chiudi ]",
            "[ Ripristina predefiniti ]"
        },
        .std_note_both_restart = "*Lingua e MSAA cambiati - riavvia il gioco!",
        .std_note_msaa_restart = "*MSAA cambiato - riavvia il gioco!",
        .std_note_lang_restart = "*Lingua cambiata - riavvia il gioco!",
        .std_note_pal = "*ROM PAL / MSAA* - riavvio richiesto",
        .std_note_dual = "*US + lang.nds / MSAA* - riavvio richiesto",
        .std_note_us = "*ROM US (solo EN) / MSAA* - riavvio richiesto",
        .std_controls = "L/R: Scheda   D-Pad: Scegli   X: OK   O/Select: Chiudi",

        .qol_rows = {
            "Editor modelli: Zoom e Tasti",
            "Mobili all'aperto",
            "Fionda apre camera cielo",
            "Avviso museo nelle tasche",
            "Scuoti alberi con attrezzi",
            "IperNook solo e saldi (1 ab.)",
            "Blatero: doni/fossili multipli",
            "Senza Sig. Resetti",
            "Combina sacchetti Stelline",
            "Sblocca abitanti scimmia",
            "Colore modello trasparente"
        },
        .qol_notes = {
            "Stick D: Zoom | L/R: Colore | Quadrato: Strumento | Tri.: Barra",
            "Mobili lasciati fuori in 3D (siediti, lampade, B: raccogli)",
            "La fionda mostra il cielo finché il colpo non finisce",
            "Piccolo segno: già al museo? (solo lettura, save intatto)",
            "Canna e retino (senza insetti vicini) scuotono con A",
            "IperNook senza visite + saldi Nook con 1 abitante",
            "Premi Quadrato da Blatero per scegliere più oggetti",
            "Salta Sig. Resetti e il contatore dopo un reset",
            "Combina i sacchetti raccolti (ID vanilla, fino a 99.000)",
            "Le 6 scimmie possono trasferirsi (save 100% vanilla)",
            "L/R sceglie trasparente (colore 0; al cambio scena; DS: nero)"
        },
        .qol_note_museum_bulk_classic = "Premi Triangolo da Blatero per scegliere più oggetti",
        .qol_controls = "L/R: Scheda   D-Pad: Scegli   X: OK   O/Select: Chiudi",

        .look_boy = "Viso (Ragazzo)",
        .look_girl = "Viso (Ragazza)",
        .look_tan = "Abbronzatura",
        .look_shoes = "Scarpe",
        .look_socks = "Calzini",
        .look_shoe_names = {
            "Predef.", "Rosso", "Nero", "Marrone", "Bianco", "Verde",
            "Giallo", "Rosa", "Viola", "Blu scuro", "Arancio", "Blu"
        },
        .look_sock_names = {
            "Predef.", "Nero", "Grigio", "Rosso", "Blu scuro", "Rosa",
            "Giallo", "Verde", "Marrone", "Viola", "Celeste"
        },
        .look_tan_level_fmt = "Livello %d",
        .look_cur_boy_fmt = "Attuale: Ragazzo #%d   |   Abbronzatura %d / 7",
        .look_cur_girl_fmt = "Attuale: Ragazza #%d   |   Abbronzatura %d / 7",
        .look_no_player = "Nessun giocatore attivo (apri in gioco)",
        .look_tip1 = "Suggerimento: X riduce alla barra live in basso.",
        .look_tip2 = "Vedi viso, abbronzatura, scarpe e calzini sul personaggio!",
        .look_note_no_player = "Solo in gioco (non nella schermata del titolo)",
        .look_note_ingame = "X: Barra in basso   D-Pad: Regola   Salvato nel .sav",
        .look_controls = "L/R: Scheda   D-Pad: Regola   X: Barra   O/Select: Chiudi",

        .wdays = { "Dom", "Lun", "Mar", "Mer", "Gio", "Ven", "Sab" },
        .dt_ingame_fmt = "Gioco: %04d-%02d-%02d (%s) %02d:%02d:%02d  [%s]",
        .dt_ingame_unknown = "Gioco: sconosciuto",
        .dt_sys_fmt = "Ora sistema Vita: %04d-%02d-%02d %02d:%02d:%02d",
        .dt_sys_unknown = "Ora sistema Vita: sconosciuta",
        .dt_mode_sys = "Sistema",
        .dt_mode_off = "Offset",
        .dt_rows = {
            "Anno",
            "Mese",
            "Giorno",
            "Ora",
            "Minuto",
            "[ Applica e Riavvia ]",
            "[ Reimposta ora di Vita ]"
        },
        .dt_note_not_title = "Solo nella schermata titolo (salva ed esci prima)",
        .dt_note_title = "Riavvia dalla schermata titolo (100% vanilla .sav)",
        .dt_controls_not_title = "L/R: Scheda   O/Select: Chiudi",
        .dt_controls_title = "L/R: Scheda   D-Pad: Regola   Quadr./Tri.: Veloce   X: OK"
    },

    /* VITA_MENU_LANG_ES (4) */
    {
        .museum_in = "En el museo",
        .museum_missing = "Falta en museo",
        .phone_hint = "[Cuadrado] Cambiar aspecto",

        .look_bar_title = "Aspecto (Vista previa)",
        .look_bar_hint = "X: Aplicar   O: Volver",

        .tabs = { "Estándar", "QoL", "Aspecto", "Fecha y Hora" },
        .headers = {
            "ACWW Vita Port  -  Estándar",
            "ACWW Vita Port  -  Funciones QoL",
            "ACWW Vita Port  -  Aspecto",
            "ACWW Vita Port  -  Fecha y Hora"
        },

        .on = "SÍ",
        .off = "NO",
        .msaa_2x = "2x (Ligero)",
        .msaa_off = "NO",
        .ctrl_classic = "Clásico (DS)",
        .game_langs = {
            "Inglés (ENG)", "Francés (FRN)", "Alemán (GER)",
            "Italiano (ITA)", "Español (SPN)"
        },

        .std_rows = {
            "Modo de pantalla",
            "Controles",
            "Elevar pivote cámara cielo",
            "Invertir stick derecho Y",
            "Interpolación 60 FPS",
            "Antialiasing (MSAA)*",
            "Mostrar FPS",
            "Idioma del menú",
            "Idioma del juego*",
            "[ Guardar y Cerrar ]",
            "[ Restablecer ]"
        },
        .std_note_both_restart = "*Idioma y MSAA cambiados - ¡reinicia el juego!",
        .std_note_msaa_restart = "*MSAA cambiado - ¡reinicia el juego!",
        .std_note_lang_restart = "*Idioma cambiado - ¡reinicia el juego!",
        .std_note_pal = "*ROM PAL / MSAA* - requiere reinicio",
        .std_note_dual = "*US + lang.nds / MSAA* - requiere reinicio",
        .std_note_us = "*ROM US (solo EN) / MSAA* - requiere reinicio",
        .std_controls = "L/R: Pestaña   Cruceta: Elegir   X: OK   O/Select: Cerrar",

        .qol_rows = {
            "Editor diseños: Zoom y Botones",
            "Muebles al aire libre",
            "Tirachinas abre cámara cielo",
            "Aviso museo en el inventario",
            "Sacudir árboles con herram.",
            "HiperNook solo y rebajas (1 vec.)",
            "Sócrates: donar/fósiles varios",
            "Sin Sr. Resetti",
            "Combinar bolsas de Bayas",
            "Desbloquear vecinos mono",
            "Color de diseño transparente"
        },
        .qol_notes = {
            "Stick D: Zoom | L/R: Color | Cuadrado: Herram. | Tri.: Barra",
            "Muebles dejados fuera en 3D (sentar, lámparas, B: recoger)",
            "El tirachinas muestra el cielo hasta terminar el disparo",
            "Insignia: ¿ya en el museo? (solo lectura, no altera .sav)",
            "Caña y red (sin bichos cerca) sacuden árboles con A",
            "HiperNook sin visita + rebajas Nook con 1 vecino",
            "Pulsa Cuadrado con Sócrates para marcar varios objetos",
            "Omite al Sr. Resetti y el contador tras reiniciar",
            "Combina bolsas recogidas (IDs vanilla, hasta 99.000)",
            "Los 6 monos pueden mudarse al pueblo (100% vanilla)",
            "L/R elige transparente (color 0; nueva escena; DS: negro)"
        },
        .qol_note_museum_bulk_classic = "Pulsa Triángulo con Sócrates para marcar varios objetos",
        .qol_controls = "L/R: Pestaña   Cruceta: Elegir   X: OK   O/Select: Cerrar",

        .look_boy = "Cara (Chico)",
        .look_girl = "Cara (Chica)",
        .look_tan = "Bronceado",
        .look_shoes = "Zapatos",
        .look_socks = "Calcetines",
        .look_shoe_names = {
            "Defecto", "Rojo", "Negro", "Marrón", "Blanco", "Verde",
            "Amarillo", "Rosa", "Morado", "Marino", "Naranja", "Azul"
        },
        .look_sock_names = {
            "Defecto", "Negro", "Gris", "Rojo", "Marino", "Rosa",
            "Amarillo", "Verde", "Marrón", "Morado", "Celeste"
        },
        .look_tan_level_fmt = "Nivel %d",
        .look_cur_boy_fmt = "Actual: Chico #%d   |   Bronceado %d / 7",
        .look_cur_girl_fmt = "Actual: Chica #%d   |   Bronceado %d / 7",
        .look_no_player = "Sin jugador activo (abrir en partida)",
        .look_tip1 = "Consejo: X abre una barra compacta abajo.",
        .look_tip2 = "¡Ve cara, bronceado, zapatos y calcetines en directo!",
        .look_note_no_player = "Solo disponible en partida (no en título)",
        .look_note_ingame = "X: Barra abajo   Cruceta: Ajustar   Guardado en .sav",
        .look_controls = "L/R: Pestaña   Cruceta: Ajustar   X: Barra   O/Select: Cerrar",

        .wdays = { "Dom", "Lun", "Mar", "Mié", "Jue", "Vie", "Sáb" },
        .dt_ingame_fmt = "Juego: %04d-%02d-%02d (%s) %02d:%02d:%02d  [%s]",
        .dt_ingame_unknown = "Juego: desconocido",
        .dt_sys_fmt = "Hora sistema Vita: %04d-%02d-%02d %02d:%02d:%02d",
        .dt_sys_unknown = "Hora sistema Vita: desconocida",
        .dt_mode_sys = "Sistema",
        .dt_mode_off = "Offset",
        .dt_rows = {
            "Año",
            "Mes",
            "Día",
            "Hora",
            "Minuto",
            "[ Aplicar y Reiniciar ]",
            "[ Restablecer hora de Vita ]"
        },
        .dt_note_not_title = "Solo en pantalla de título (guarda y sal primero)",
        .dt_note_title = "Reinicia limpio desde el título (100% vanilla .sav)",
        .dt_controls_not_title = "L/R: Pestaña   O/Select: Cerrar",
        .dt_controls_title = "L/R: Pestaña   Cruceta: Ajustar   Cuadr./Tri.: Rápido   X: OK"
    }
};

#endif /* ACWW_VITA_MENU_I18N_H */
