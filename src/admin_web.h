// Admin web page on port 8080 (HomeSpan owns port 80 for HomeKit).
#pragma once

#define HISTORY_CSV_PATH "/cistern_history.csv"
#define NODE_BIN_PATH    "/node.bin"

void adminWebBegin();  // call once Wi-Fi is up
void adminWebLoop();   // call from loop()
