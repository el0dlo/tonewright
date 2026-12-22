// Sound library (patches = instrument + settings + effect chain) and the built-in loop library.
#pragma once
#include "engine.h"
#include <string>
#include <utility>
#include <vector>

typedef std::vector<std::pair<std::string, float>> ParamList;
struct FxDef { std::string type; ParamList params; };
struct PatchDef {
    std::string category, name, inst;
    ParamList params;
    std::vector<FxDef> fx;
};
struct LoopDef {
    std::string category, name, patch;
    int bars;
    std::vector<Note> notes;
};

const std::vector<PatchDef>& patches();
const PatchDef* findPatch(const std::string& name);
void applyPatch(Track& t, const PatchDef& p, int sr);  // caller holds the engine lock
const std::vector<LoopDef>& loops();
const LoopDef* findLoop(const std::string& name);
std::vector<Note> loopNotes(const LoopDef& l, int transpose);  // drums are never transposed
void buildDemoSong(Engine& e);  // caller holds the engine lock; project must be empty
