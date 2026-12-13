// cmecheck: the engine's core from a console, for checking it against a running Azahar.
//   cmecheck status                     the emulator, the game, how much of its memory is mapped
//   cmecheck read <address> [bytes]     a hex dump at a 3DS address
//   cmecheck scan <u8|u16|u32> <value>  a first scan for a value (code, heap and linear memory)
//   cmecheck saves                      the game's save folder and its files
//   cmecheck findsave <file> <offset>   where that save file's byte at <offset> is in memory
//   cmecheck dump <address> <bytes> <file>, cmecheck tables (every candidate page table)
//   cmecheck pointers <address> [levels] [largest offset]   pointer chains from static data to an address
//   cmecheck write <address> <u8|u16|u32|f32> <value>     writes a value into the game, then reads it back
//   cmecheck follow <address> <type> <seconds> [value]     the value's changes for a while; with a value, held
//                                                          there (frozen) meanwhile, as the watch list's lock
//   cmecheck selftest <address>   signed sizes, bit comparisons, undo and finding bytes, with values written at an
//                                 address the game leaves alone (8 bytes there, put back afterwards)
#include "azahar.h"
#include "memsearch.h"
#include "pointers.h"
#include "saves.h"
#include "scanner.h"
#include "util.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

namespace
{
const std::vector<ScanRange> kRanges = {{0x00100000, 0x10000000}, {0x14000000, 0x1C000000}, {0x30000000, 0x40000000}};

bool WaitReady(Azahar &az, int seconds)
{
    for (int i = 0; i < seconds * 20; i++)
    {
        az.Update();
        if (az.State() == AzState::Ready && az.TitleId())
            return true;
        Sleep(50);
    }
    return az.State() == AzState::Ready;
}

VType TypeOf(const std::string &t)
{
    return t == "f32" ? VType::F32 : t == "u32" ? VType::U32 : t == "u16" ? VType::U16 : t == "s8" ? VType::S8
           : t == "s16" ? VType::S16 : t == "s32" ? VType::S32 : VType::U8;
}

uint32_t Number(const char *s)
{
    double v = 0;
    ParseNumber(s, v, false);
    return static_cast<uint32_t>(v);
}
} // namespace

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        puts("usage: cmecheck status | read <address> [bytes] | scan <u8|u16|u32> <value> | saves | findsave <file> <offset>\n"
             "       | write <address> <u8|u16|u32|f32> <value> | follow <address> <type> <seconds> [value to hold]");
        return 2;
    }
    const std::string cmd = argv[1];
    Azahar az;
    const bool ready = WaitReady(az, 30);
    printf("state: %s\n", az.StatusText().c_str());
    printf("pid %u, title %s, window \"%s\"\n", az.Pid(), TitleHex(az.TitleId()).c_str(), az.WindowTitle().c_str());
    printf("user folder: %s\n", Utf8(az.UserDir()).c_str());
    if (!ready)
        return 1;

    if (cmd == "status")
    {
        const char *names[] = {"code/static 0x00100000-0x08000000", "heap 0x08000000-0x10000000", "other 0x10000000-0x14000000",
                               "linear 0x14000000-0x1C000000", "other 0x1C000000-0x30000000", "linear 0x30000000-0x40000000"};
        const uint32_t bounds[] = {0x00100000, 0x08000000, 0x10000000, 0x14000000, 0x1C000000, 0x30000000, 0x40000000};
        for (int i = 0; i < 6; i++)
        {
            uint64_t bytes = 0;
            const auto runs = az.Runs(bounds[i], bounds[i + 1]);
            for (const MemRun &r : runs)
                bytes += r.size;
            printf("  %-36s %6.2f MB mapped in %zu runs\n", names[i], bytes / 1048576.0, runs.size());
        }
    }
    else if (cmd == "pointers" && argc >= 3)
    {
        const uint32_t target = Number(argv[2]);
        const int levels = argc >= 4 ? static_cast<int>(Number(argv[3])) : 2;
        const uint32_t maxOffset = argc >= 5 ? Number(argv[4]) : 0x2000;
        PointerScanner ps;
        const DWORD start = GetTickCount();
        ps.Start(az, target, levels, maxOffset);
        while (ps.Busy())
        {
            Sleep(20);
            ps.Poll();
        }
        printf("pointers to %s (%d levels, offsets up to 0x%X): %zu chains%s in %lu ms %s\n", Hex32(target).c_str(), levels,
               maxOffset, ps.Results().size(), ps.Capped() ? " (capped)" : "", GetTickCount() - start, ps.Message().c_str());
        for (size_t i = 0; i < ps.Results().size() && i < 15; i++)
        {
            uint32_t now = 0;
            const bool ok = ResolveChain(az, ps.Results()[i], now);
            printf("  %-40s -> %s%s   %s\n", FormatChain(ps.Results()[i]).c_str(), ok ? Hex32(now).c_str() : "?",
                   ok && now == target ? "" : " (DIFFERENT)", ChainCondition(ps.Results()[i], VType::U8).c_str());
        }
        // The narrowing filters: the target's own value keeps every chain, another address none.
        uint8_t value = 0;
        az.Read(target, &value, 1);
        const size_t all = ps.Results().size();
        const size_t reading = ps.KeepReading(az, VType::U8, value);
        const size_t elsewhere = ps.KeepLeadingTo(az, target + 4);
        printf("filters: %zu of %zu kept reading %u; %zu kept leading to %s\n", reading, all, value, elsewhere,
               Hex32(target + 4).c_str());
    }
    else if (cmd == "tables")
    {
        // Every candidate page table: how much each maps, and whether it agrees with the one in use.
        std::vector<uint64_t> used, t;
        az.ReadTableAt(az.TableAddress(), used);
        for (uint64_t c : az.Candidates())
        {
            az.ReadTableAt(c, t);
            int mapped = 0, same = 0, heap = 0, linear = 0;
            for (uint32_t i = 0; i < Azahar::kPages; i++)
            {
                mapped += t[i] != 0;
                same += t[i] != 0 && t[i] == used[i];
                heap += t[i] != 0 && i >= 0x8000 && i < 0x10000;
                linear += t[i] != 0 && i >= 0x14000 && i < 0x1C000;
            }
            printf("  table at %016llX%s: %d pages mapped (heap %d, linear %d), %d the same as the one in use; code %016llX\n",
                   static_cast<unsigned long long>(c), c == az.TableAddress() ? " (in use)" : "", mapped, heap, linear, same,
                   static_cast<unsigned long long>(t[0x100]));
        }
    }
    else if (cmd == "read" && argc >= 3)
    {
        const uint32_t va = Number(argv[2]);
        const uint32_t n = argc >= 4 ? Number(argv[3]) : 64;
        std::vector<uint8_t> b(n), ok;
        az.ReadRange(va, n, b.data(), &ok);
        for (uint32_t i = 0; i < n; i += 16)
        {
            printf("%08X ", va + i);
            for (uint32_t j = i; j < i + 16 && j < n; j++)
                printf(" %02X", b[j]);
            printf("\n");
        }
    }
    else if (cmd == "write" && argc >= 5)
    {
        const uint32_t va = Number(argv[2]);
        const VType t = TypeOf(argv[3]);
        uint8_t before[4] = {}, bytes[4] = {}, after[4] = {};
        std::string why;
        if (!EncodeValue(t, argv[4], bytes, &why))
        {
            printf("not a value: %s\n", why.c_str());
            return 1;
        }
        const bool read = az.Read(va, before, VSize(t));
        const bool wrote = az.Write(va, bytes, VSize(t));
        const bool back = az.Read(va, after, VSize(t));
        printf("can write %d; %s %s: %s -> wrote %s (%d) -> reads %s, %s\n", az.CanWrite() ? 1 : 0, Hex32(va).c_str(),
               VTypeName(t), read ? FormatValue(t, Decode(t, before)).c_str() : "unreadable",
               FormatValue(t, Decode(t, bytes)).c_str(), wrote ? 1 : 0, back ? FormatValue(t, Decode(t, after)).c_str() : "unreadable",
               back && std::memcmp(after, bytes, VSize(t)) == 0 ? "the same" : "NOT the same");
    }
    else if (cmd == "selftest" && argc >= 3)
    {
        const uint32_t va = Number(argv[2]);
        const std::vector<ScanRange> page = {{va & ~0xFFFu, (va & ~0xFFFu) + 0x1000}};
        uint8_t saved[8];
        if (!az.Read(va, saved, 8))
        {
            puts("can't read there");
            return 1;
        }
        int fails = 0, checks = 0;
        auto check = [&](bool ok, const char *what) {
            checks++;
            fails += !ok;
            printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
        };
        auto put = [&](uint8_t v) { az.Write(va, &v, 1); };
        auto run = [&](Scanner &s) {
            while (s.Busy())
            {
                Sleep(5);
                s.Poll();
            }
        };
        auto kept = [&](const Scanner &s) {
            return std::find(s.Listed().begin(), s.Listed().end(), va) != s.Listed().end();
        };
        // Signed: 1 to -1 went down as 1 byte signed, up as 1 byte without a sign.
        for (VType t : {VType::S8, VType::U8})
        {
            Scanner s;
            put(1);
            s.First(az, page, t, true, Cmp::Unknown, 0, 0);
            run(s);
            put(0xFF);
            s.Next(az, Cmp::Decreased, 0, 0);
            run(s);
            check(kept(s) == (t == VType::S8), t == VType::S8 ? "s8: 1 -> -1 went down" : "u8: 1 -> 255 didn't go down");
        }
        {
            Scanner s;
            put(0xFE);      // -2
            s.First(az, page, VType::S8, true, Cmp::Between, -5, 0);
            run(s);
            check(kept(s), "s8: -2 is between -5 and 0");
            s.First(az, page, VType::S8, true, Cmp::Exact, -2, 0);
            run(s);
            check(kept(s), "s8: -2 equals -2");
            s.First(az, page, VType::U8, true, Cmp::Greater, 200, 0);
            run(s);
            check(kept(s), "u8: 254 is bigger than 200");
            s.First(az, page, VType::S8, true, Cmp::Greater, 200, 0);
            run(s);
            check(!kept(s), "s8: -2 isn't bigger than 200");
            uint8_t b[2] = {0xFE, 0xFF};
            check(Decode(VType::S8, b) == -2 && Decode(VType::S16, b) == -2 && Decode(VType::U16, b) == 65534, "decoding -2");
            uint8_t e[4];
            std::string why;
            check(EncodeValue(VType::S16, "-2", e, &why) && e[0] == 0xFE && e[1] == 0xFF, "encoding -2 as 2 bytes");
        }
        // Bits: one turning on, then nothing; undo goes back a step.
        {
            Scanner s;
            put(0x01);
            s.First(az, page, VType::U8, true, Cmp::Unknown, 0, 0);
            run(s);
            put(0x09);
            s.Next(az, Cmp::BitOn, 0, 0);
            run(s);
            check(kept(s), "bit 3 turned on: kept by \"A bit turned on\"");
            const uint64_t afterOn = s.Count();
            s.Next(az, Cmp::BitOff, 0, 0);
            run(s);
            check(!kept(s), "nothing turned off since: dropped by \"A bit turned off\"");
            check(s.CanUndo(), "undo offered");
            s.Undo();
            check(kept(s) && s.Count() == afterOn && s.Round() == 2 && !s.CanUndo(), "undo: back to the scan before, one step");
            put(0x08);
            s.Next(az, Cmp::BitOff, 0, 0);
            run(s);
            check(kept(s), "bit 0 turned off: kept by \"A bit turned off\"");
            Scanner t;
            put(0x10);
            t.First(az, page, VType::U8, true, Cmp::Unknown, 0, 0);
            run(t);
            put(0x30);
            t.Next(az, Cmp::BitOff, 0, 0);
            run(t);
            check(!kept(t), "0x10 -> 0x30: no bit turned off");
        }
        // Finding bytes, anywhere in memory.
        {
            const uint8_t mark[8] = {'C', 'M', 'E', 'T', 'E', 'S', 'T', '!'};
            az.Write(va, mark, 8);
            const auto hits = FindBytes(az, {{0x00100000, 0x40000000}}, mark, 8, 1000);
            check(std::find(hits.begin(), hits.end(), va) != hits.end(), "finding bytes written there");
            printf("     (%zu matches)\n", hits.size());
        }
        az.Write(va, saved, 8);
        uint8_t back[8];
        check(az.Read(va, back, 8) && std::memcmp(back, saved, 8) == 0, "the 8 bytes put back");
        printf("%d checks, %d failed\n", checks, fails);
        return fails ? 1 : 0;
    }
    else if (cmd == "follow" && argc >= 5)
    {
        const uint32_t va = Number(argv[2]);
        const VType t = TypeOf(argv[3]);
        const int ms = static_cast<int>(Number(argv[4])) * 1000;
        uint8_t hold[4] = {};
        const bool holding = argc >= 6 && EncodeValue(t, argv[5], hold, nullptr);
        uint8_t last[4] = {}, now[4];
        bool have = false;
        int changes = 0, rewrites = 0;
        const DWORD start = GetTickCount();
        while (static_cast<int>(GetTickCount() - start) < ms)
        {
            if (az.Read(va, now, VSize(t)))
            {
                if (holding && std::memcmp(now, hold, VSize(t)) != 0)
                {
                    rewrites++;     // the game changed it: put it back
                    az.Write(va, hold, VSize(t));
                }
                if (!have || std::memcmp(now, last, VSize(t)) != 0)
                {
                    if (have)
                        changes++;
                    if (changes < 12 || !have)
                        printf("  %6lu ms: %s\n", static_cast<unsigned long>(GetTickCount() - start), FormatValue(t, Decode(t, now)).c_str());
                    std::memcpy(last, now, 4);
                    have = true;
                }
            }
            Sleep(10);
        }
        az.Read(va, now, VSize(t));
        printf("%s %s over %d s: %d changes seen%s, now %s\n", Hex32(va).c_str(), VTypeName(t), ms / 1000, changes,
               holding ? (", " + std::to_string(rewrites) + " written back").c_str() : "", FormatValue(t, Decode(t, now)).c_str());
    }
    else if (cmd == "dump" && argc >= 5)
    {
        const uint32_t va = Number(argv[2]);
        const uint32_t n = Number(argv[3]);
        std::vector<uint8_t> b(n);
        const size_t got = az.ReadRange(va, n, b.data(), nullptr);
        std::ofstream(argv[4], std::ios::binary).write(reinterpret_cast<const char *>(b.data()), n);
        printf("dumped %u bytes (%zu readable) from %s\n", n, got, Hex32(va).c_str());
    }
    else if (cmd == "scan" && argc >= 4)
    {
        const std::string t = argv[2];
        const VType type = TypeOf(t);
        Scanner scan;
        const DWORD start = GetTickCount();
        scan.First(az, kRanges, type, true, Cmp::Exact, Number(argv[3]), 0);
        while (scan.Busy())
        {
            Sleep(20);
            scan.Poll();
        }
        printf("first scan: %llu found in %lu ms%s\n", static_cast<unsigned long long>(scan.Count()), GetTickCount() - start,
               scan.Message().c_str());
        for (size_t i = 0; i < scan.Listed().size() && i < 20; i++)
            printf("  %s\n", Hex32(scan.Listed()[i]).c_str());
        // A next scan for "unchanged", to exercise it.
        const DWORD start2 = GetTickCount();
        scan.Next(az, Cmp::Unchanged, 0, 0);
        while (scan.Busy())
        {
            Sleep(20);
            scan.Poll();
        }
        printf("next scan (unchanged): %llu left in %lu ms\n", static_cast<unsigned long long>(scan.Count()), GetTickCount() - start2);
    }
    else if (cmd == "saves")
    {
        SaveWatcher saves;
        saves.SetGame(az.TitleId(), az.UserDir());
        printf("save folder: %s %s\n", Utf8(saves.Folder()).c_str(), saves.Message().c_str());
        Sleep(1100);
        saves.Poll();
        for (const SaveFileHistory &f : saves.Files())
            printf("  %s: %zu copies, last %zu bytes\n", Utf8(f.rel).c_str(), f.versions.size(),
                   f.versions.empty() ? 0 : f.versions.back().data.size());
    }
    else if (cmd == "findsave" && argc >= 4)
    {
        std::ifstream f(argv[2], std::ios::binary);
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        const uint32_t off = Number(argv[3]);
        const DWORD start = GetTickCount();
        const SaveInMemory found = FindSaveOffset(az, kRanges, data, off);
        printf("%s (%lu ms)\n", found.how.c_str(), GetTickCount() - start);
        for (uint32_t va : found.addresses)
        {
            uint8_t live = 0;
            az.Read(va, &live, 1);
            printf("  offset 0x%X -> %s, now %u (file has %u)\n", off, Hex32(va).c_str(), live, off < data.size() ? data[off] : 0);
        }
    }
    else
    {
        puts("unknown command");
        return 2;
    }
    return 0;
}
