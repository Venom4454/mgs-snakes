#pragma once
// Save sync with a recomp-saves server: the port's side of the shared engine
// (recomp_saves_sync.h / recomp_saves_client.h, copied unchanged from the recomp-saves project).
// On only when the user folder holds save_server.json ({"url": "http://<server>:42420", "token":
// "<from the server's add-device>", "device": "<name>"}); without it nothing changes and the
// menus show nothing of it.
//
// What is synced: the USA release's memory card image, whole (saves/GGSEA4_A.raw where hw.cpp
// keeps it; the card's other files too, since Psycho Mantis reads them), as save set "saves" of
// game "twinsnakes". The engine asks the server before the game boots: a newer card from another
// device replaces this one (backed up in save-sync/backups/ first), a card changed here goes up,
// and when both changed the launcher (or the in-game menu) asks which to keep. During play each
// save the game writes goes up once the card has been quiet for 3 s, and quitting sends the last.
// Discs 1 and 2 share the card. The European and Japanese releases keep cards of their own, which
// are not synced.
#include <string>

namespace rt::savesync {

// At start, after the settings and before the launcher: starts the engine's worker (and its
// check with the server) when save_server.json is there. Never in test runs (R2_BACKGROUND,
// R2_HEADLESS, R2_INPUT, R2_CARD_A, R2_NO_CARD) unless R2_SYNC_TEST=1.
void init();
// main.cpp, just before hwInit mounts the card: waits for the start check (a few seconds at
// most). From here on the card is the game's: a download no longer replaces it.
void beforeBoot();
// true: sync is on and this is the synced card's image file (hw.cpp cardInit, the save importer)
bool covers(const std::string& cardPath);
// hw.cpp cardFlush, around each write to the synced card's file (on the game's thread)
void cardWriteBegin();
void cardWriteEnd();
// the save importer replaced the synced card's file
void cardReplaced();
// Quitting (main.cpp quitToDesktop, after the card is flushed): uploads a card that changed,
// waiting a few seconds at most
void finish();
// For the menu: false when the game (or the disc chosen in the launcher) is another release
// than the synced card's
bool coversRunningRelease();

}  // namespace rt::savesync
