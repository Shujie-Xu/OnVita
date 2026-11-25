#pragma once

void krkrvita_yuri_input_initialize(const char* profile_path);
void krkrvita_yuri_input_pump();
// Button presses and touches so far, for -perf=yes response times.
unsigned krkrvita_yuri_input_presses();
void krkrvita_yuri_input_shutdown();
