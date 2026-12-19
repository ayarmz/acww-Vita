# PAL_AUDIT_HANDOFF (US `ADME` Code -> PAL `ADMP` ROM, PS Vita)
Status: Audit fertig (read-only). Noch KEIN Code geaendert, KEIN Build. 24h-Format ignorieren (geht).
Architektur: Port kompiliert US-Decomp nativ; laedt PAL-ROM (`sLangMode==1`) oder US+lang.nds (`==2`) via `modern/host/card.c` + `modern/host/port_lang.c` (Hook in `FS_ConvertPathToFileID`, `src/autoload_2/unk_02119434.c`). Pfade ohne fuehrendes `/` werden NICHT lokalisiert (`port_lang.c:222`).
Regeln: nur in `acww-decomp/`, gezielt oeffnen, kein repo-weites Suchen. Pro Paket eigener Chat + Build-Test.

## Paket 1 - Audio / `sound_dataEUR.sdat`  (Prio 1)
- [x] **Tom Nook zu tief**: `vita_detect_eur_voices()` in `src/autoload_2/unk_020f0dec.cpp:134-255`.
  - Z.140: `return` wenn `SSAR 0` cnt0 >= 492 -> hartcodiert US (`SBNK 133/134/135`, `SSAR0[207/302/397]`).
  - Z.150-233: gieriger Scan `arc 0..230`, erste 3 Runs (`len>=60`, `player==7`) -> slot 0/1/2 ohne Boy/Girl/Man-Pruefung.
  - Nook = `voiceType 3` (`src/main/unk_02077ac4.cpp:6518`, `sSpNpcInfoTable`) -> `SndMgr_PlayVoice` slot 1 (Girl) + `y -= 400` (`src/autoload_2/unk_020ef150.cpp:133-140`). Falsche Bank in slot 1 = zu tief.
  - Fix: Slot-Reihenfolge verifizieren (Boy/Girl/Man; Boot-Log `[snd] arc info=...` in `unk_0210b448.c:353` nutzen), Detection auch bei cnt0>=492 pruefen.
  - Vorlage: `sPersonalityVoiceTypes` `src/main/unk_02003008.cpp:64`.
- [x] **Haus-Instrumente (Cello) stumm**: `MelodyBeat_Start` `src/autoload_2/unk_020f4a5c.cpp:508-552` (Z.543-548) und `MelodyPlayer_LoadSeqArcAndBank` (Z.308-315) fragen `NNS_SndArcGetSeqArcSeqParam(sid, 0)` ab (Entry 0 = stummer Header). Echte Instrumenten-Bank steht in Entry 1 (`MelodyBeat_PlayStep` Z.617 nutzt `v+1`). Player 15 hat keinen Heap -> Bank/SWAR muss vorgeladen werden. Fix: Entry 1 (ggf. 0 und 1) lesen und Bank dieses Eintrags laden.
  - Zusaetzlich pruefen: `sid` 192..208 (`src/ov004/unk_ov004_02233074.cpp`, `FtrInstrument` in `src/ov004/unk_ov004_02209f70.cpp:1233-1240`) passt zu EUR-SSAR-Indizes; `NNS_SndArcLoadWaveArc(9)` / `SndMgr_LoadBank(144)` in `SndScene10::load` `unk_020f0fb4.cpp:330-368`; `subHeap` 0x10000 in `unk_020f0dec.cpp:292` (OOM?).
- [x] **Umlaut-Stimmen**: `sCharSortKeyTable[0xe0]` (`src/main/unk_020501d4.cpp:97-126`) mappt ae/oe/ue/ss/Akzente auf 0x25; `SndMgr_PlayTalkVoice` (`src/autoload_2/unk_020ee98c.cpp:36-37`) macht `if (a==37) return;` -> stumm.
  - VORGABE: Fallback-Mapping (ae->a, oe->o, ue->u, ss->s, Akzente->Basisvokal) direkt in `SndMgr_PlayTalkVoice` umsetzen. `sCharSortKeyTable` NICHT aendern, falls fuer Sortierung genutzt (erst Nutzer pruefen).
  - Game-Codes: Ae=75 Oe=93 Ue=98 ss=101 ae=106 oe=124 ue=129.
- [x] Verifikation SDAT-INFO (nur pruefen): Stadtmelodie/Tuerglocken `unk_020f4a5c.cpp` (SSAR `v+4`, `v-0x2e`, 209..215; Banks `0x1db..0x1de`, `v+0x1df`, `v+0x1ad`); Outdoor `Bank 143`, Event `Bank 178` (`SndScene01::setBankVariant`), Keyboard-SFX `SSAR 3` (`unk_020ef150.cpp:686`); Gyroiden (`unk_020f7a5c.cpp:92`, Player 17), K.K. Radio SEQ 176..245, Live 99..171, Hourly 22..45, TV 0xac..0xaf/0xf6/247.

## Paket 2 - Tastatur `ov095` + Relativpfade / Menue-Assets  (Prio 2)
- [x] `modern/host/port_lang.c:222` (`if (path[0] != '/') return 0;`): Relativpfade (`menu/...`) normalisieren (virtuelles `/` voranstellen) und lokalisieren. Regeln fuer `_us`/`E`-Suffixe ergaenzen (nur wenn PAL-Dateien existieren - erst NitroFS-Liste der PAL-ROM pruefen!).
- [x] `src/ov095/unk_02292360.cpp:129-149`: Pfade `menu/chat2/key6/7/8.bch`, `b_key*.bsc`, `b_chtk*.bsc` (relativ, daher immer US-QWERTY).
- [x] `src/ov095/unk_02292360.cpp:78-83`: `sKeyCodesPage1Lower/Upper/Alt[54]` (US-QWERTY), `sKeyCodesPage3[56]` (Akzente; enthaelt ae/oe/ue/ss). **VERIFIZIERT gegen PAL-ROM (`ov95`)**: PAL hat keine separaten Sprach-Tastatur-Layouts (auch DE nutzt QWERTY + Akzent-Tab Page 3); `sKeyCodesPage1Lower/Upper/Alt` und `sKeyCodesPage3` sind byte-identisch zur US-ROM. Einzige Differenz: `sKeyCodesPage2[6]` ist in PAL `147` statt US `201` (gefixt via `host_lang_get_mode() != 0`).
  - VORGABE: Keycode-Tabellen EXAKT an die in der PAL-ROM gezeichneten `menu/chat2/key*`-Texturen/Layouts anpassen. (Erledigt via PAL-`ov95`-Dump.)
- [x] Weitere Assets ohne `/` (alle ueber Fix oben): Title `menu/title/bg_us.*` (`src/ov147/unk_ov147_022918e0.cpp:835-838`), BBS `menu/bbs/b_bbs_us.bsc` (`src/ov113/unk_02291f60.cpp:435`), `menu/chat2/b_bbs_us.bsc` (`src/ov112/unk_ov112_02296840.cpp:691`), Bank `menu/bank/f1_bg_us.bsc` (`src/ov130/unk_ov130_02292360.cpp:79`), Clock `menu/clock/bg{b..e}_us.bsc` (`src/ov134/unk_ov134_02291f60.cpp:1810`), `menu/nin/ninE/arrE` (`src/main/unk_020b4174.cpp:166-171`), Banner `menu/han/bg%dE.bch` (`src/ov124/unk_ov124_02296840.cpp:121`), plus `menu/paper|letter|music|map|catalog`.
- Hinweis: Laden-Schilder `/str/arc/12..16` bereits ueber Regel 0 (`port_lang.c:235-325`) ok.

## Paket 3 - Auto-Systemsprache Vita (Erststart)  (Prio 3, klein)
- [x] `CMakeLists.txt:246-279`: `SceAppUtil_stub` aus `if(ACWW_HAVE_VITAGL)` (Z.269) in unbedingten `target_link_libraries`-Block.
- [x] `modern/host/main.c` (`card_init` Z.237, `pxi7_init` Z.257): `sceAppUtilInit()` frueh aufrufen (bisher nirgends in `modern/host/`), VOR erstem `vita_config_get_ds_lang()`.
- [x] `modern/host/vita_config.c`: `vita_config_defaults()` Z.24-34 setzt `ds_firmware_lang=1`, `menu_lang=0`; `vita_config_load()` Z.83-129. Flag `has_ds_lang` beim Parsen; nur wenn Key fehlt: `sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG,&l)`. Mapping: GERMAN->3, FRENCH->2, ITALIAN->4, SPANISH->5, ENGLISH_US/GB/Fehler/sonst->1. Gespeicherten Wert nie ueberschreiben; ggf. erkannten Wert in config.ini persistieren.
- Kette: `pxi7.c:147-151` (`u[0x64] = ds_lang&7`, Kopie `pxi7.c:695`) -> `port_lang.c:119` `Port_LangInit` (`vita_config_get_pal_lang_code`). Menue-Sprache (`menu_lang`) ggf. mit setzen/abstimmen.

## Paket 4 - Textparser-Sicherheit, Puffer, Grammatik  (Prio 4)
- [x] `src/main/unk_02065e88.cpp:863-879` `TalkParser::dispatchTag`: NULL-Check Funktionszeiger (group>=12 && !=0xff); Z.882-1110 `tagGroup00..0b/Ff` und `TalkRenderProcessor` Z.277-316: Bounds-Check `tag.id`; `TalkRenderProcessor::tagGroup00` NULL-Check.
- [x] `src/main/unk_020a6974.cpp:485-494` `BmgReader::readText`: bei Laenge >= `getBufferSize()` (0x200 `BmgReader512`, 0x400 `BmgReader1K`, 0x800 `TalkBmgReader`) auf size-1 klemmen und NUL setzen.
- [x] `src/main/unk_02061478.cpp:460-463` `ItemInfo_GetNameForm`: `Unk_02061e0c_InRange`/`_Conv` wie in `ItemInfo_GetName` (Z.436-444) ergaenzen.
- [x] `src/main/unk_0206c768.cpp:63-83` `MailCheck_LoadWordList`: `cnt` auf 0x2fe (766) begrenzen (`sMailCheckWords[0x8fc]`, `sMailCheckWordUses[0xc0]`).
- [x] `ItemName::capacity()` (`src/main/unk_02062530.cpp:396`, 0x11) / `dma.bin`-Stride 0x20 (`src/main/unk_02052b50.cpp:124`).
  - VORGABE: KEINE riskanten Struct-Groessenaenderungen ohne vorherige Pruefung (Layout, sizeof-Abhaengigkeiten, Save-/Mail-Strukturen). Sicherheit/NUL-Terminierung zuerst (Kopien an capacity klemmen + NUL). Truncation lieber akzeptieren als Struct vergroessern.
- [x] `src/main/unk_020b2c50.cpp`: `String_GetArticle` Z.944 (<0x10 Eintraege, 10 Zeichen), `StringExpander::setAttr` Z.472-474 (max 3 Formen); `beginTabooCheck` Z.995-1062 (`BmgReader1K` 0x400; Fehlschlag deaktiviert Filter still -> Logging). Filter-Pfad selbst OK (`/script/ENG/string/st_taboo.bmg` -> LANG).
- [x] `src/main/unk_0203cbc0.cpp:103-119` `MailTextExpander::onTag` bricht bei Gruppen ausser 0/4/0xb ab (nur pruefen).
- Font ok: `sGameCharToAsciiTable`/`sToUpperPairs` (`unk_020501d4.cpp:80-172`) enthalten alle DE/FR/ES/IT-Zeichen.

## Paket 5 - Overlay-Loader  (Prio 5, Risiko)
- [x] `src/autoload_2/unk_02119f84.c:188-201` (`FS_LoadOverlay`) und `unk_0211a49c.c:149-179` (`FS_LoadOverlayInfo`): lesen OVT der PAL-ROM (`romHeader+0x50`), obwohl alle US-Overlays nativ gelinkt (`FS_LoadOverlayImage` -> 1). Abweichende PAL-Overlay-Anzahl/IDs -> falsche `info.header.id` an `HostOverlay_Load` (`modern/host/overlay.c`). Fix: Overlay-ID direkt an Host weiterreichen, nicht von PAL-OVT abhaengig machen; erst PAL-OVT vs. US-OVT vergleichen (Log).

## Savegame / Region (nur Info, kein Patch)
- OK: Marker `0x8a` (`src/main/unk_0209d81c.cpp:169`, `SaveData::isValid` `unk_0209dc94.cpp:139-144`), Slots 0x15fe0/0x15fe0/0x11df4, Offsets 0/0x15fe0/0x2e20c (`unk_0209eb94.cpp:2465,2479`), 16-Bit-Checksumme identisch US/PAL. Namen/Briefe im 1-Byte-Gamechar-Satz (0x00..0xdf), identisch.
- OK: keine `ADME`/`ADMP`-Checks in Kalender/Feiertage/Besucher; nur `card.c` (PAL-Erkennung) und ungenutzte WFC-Strings (`unk_0209eb94.cpp:2440-2444`).
- Hinweis: keine hartcodierten numerischen NitroFS-FileIDs; alle ueber Pfad aufgeloest.

## Arbeitsweise Folge-Chats
- Reihenfolge: 3 (klein, schnell) -> 1 -> 2 -> 4 -> 5 (oder nach Nutzerwunsch). Pro Paket Docker-Build nur nach Freigabe.
- Port-Logs (`[snd] ...`) fuer SDAT-Indizes nutzen; `git status` zeigt uncommitted Port-Aenderungen - nichts zuruecksetzen.
