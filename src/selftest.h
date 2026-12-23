#pragma once
#include "ui.h"
#include <cstdio>

extern int fails;
#define CHECK(c) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s line %d: %s\n", __FILE__ + (sizeof(__FILE__) > 24 ? sizeof(__FILE__) - 24 : 0), __LINE__, #c); } } while (0)
void pump(Engine& e, int frames);  // runs the audio callback as a sound card would
void checkFeatures(MainWindow& win, Studio& st);
