// Finding bytes in the game's memory: used to find where a save file's contents sit in RAM, so an
// offset in the file becomes a 3DS address.
#pragma once
#include "azahar.h"
#include "scanner.h"

#include <cstdint>
#include <string>
#include <vector>

// Every 3DS address in `ranges` where `pattern` is found (at most `most`).
std::vector<uint32_t> FindBytes(const Azahar &az, const std::vector<ScanRange> &ranges, const uint8_t *pattern,
                                size_t length, size_t most);

struct SaveInMemory
{
    std::vector<uint32_t> addresses;   // the 3DS address of the file's byte at `offset`, per copy found
    std::string how;                   // what was searched for, for the user
};

// Finds the RAM copy of the save file around `offset`: searches memory for stretches of the file
// near it (not the byte itself, which may have changed since) and turns each match into the
// address of `offset`.
SaveInMemory FindSaveOffset(const Azahar &az, const std::vector<ScanRange> &ranges, const std::vector<uint8_t> &file,
                            uint32_t offset);
