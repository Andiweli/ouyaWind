#pragma once
// Where the game's folders are (platform/android/files.cpp). filesInit first of all, with the internal storage's folder
void filesInit(const char* storage);
const char* filesHome();
const char* filesData();
