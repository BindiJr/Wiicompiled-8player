#pragma once
// The TV screen's broadcast graphics (docs/8-player/22-tv-director-ideas.md, idea 5): a snapshot of
// the standings and the current shot, built once per race step by eight_view_mode.cpp and drawn over
// the TV cell by settings_overlay.cpp. Nothing here is fed back to the game.

#include <cstdint>

struct EightViewTvBoardRow {
    uint8_t position = 0;   // 1 = first
    uint8_t player = 0;     // 1-8, 0 for a CPU
    char character[4] = {}; // three-letter character code
    bool finished = false;
    bool onTv = false;      // the TV camera follows this racer
    uint8_t lapsBehind = 0; // whole laps behind the racer ahead
    float interval = -1.0f; // seconds behind the racer ahead; < 0 when unknown (or the leader)
};

struct EightViewTvBoard {
    // The TV cell, as fractions of the game picture.
    float cellX = 0.0f, cellY = 0.0f, cellW = 0.0f, cellH = 0.0f;
    uint32_t stage = 0; // Raceinfo stage: 1 countdown, 2 race, 4 finished
    bool nativeTower = false; // the game's result rows show the standings; draw no tower here
    bool nativeLive = false;  // the game's LIVE graphic (CtrlRaceLive) is shown; draw no LIVE bug here
    bool nativeCaption = false; // the lower third is made of game controls; draw none here
    uint32_t lap = 0;   // the leader's lap
    uint32_t laps = 0;  // the race's lap count, 0 when unknown
    uint32_t rows = 0;
    EightViewTvBoardRow row[12];
    // Lower third for the current shot.
    char title[48] = {};
    char subtitle[64] = {};
    uint8_t captionPlayer = 0;  // player whose colour the caption uses, 0 for none
    uint32_t captionSteps = 0;  // race steps since the shot began
};

// False when there is no TV screen in a running race.
bool EightViewGetTvBoard(EightViewTvBoard& out);
