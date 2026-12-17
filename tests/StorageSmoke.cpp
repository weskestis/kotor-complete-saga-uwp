// SPDX-License-Identifier: GPL-3.0-or-later
// Windows CI runs the WinRT folder and stream code against synthetic folders.
// No physical removable device is enumerated or modified by this test.
#ifndef SAGA_USB_SMOKE
#error StorageSmoke needs the folder-only SAGA_USB_SMOKE entry point
#endif
#include "UsbFiles.hpp"
#include "GameFiles.hpp"
#include "TextureLibrary.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using kotor::xbox::usbFixture;
using kotor::xbox::internalPrologueFixture;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Action>
void expectFailure(Action action, const char* problem) {
    try { action(); }
    catch (const std::runtime_error& e) {
        require(*e.what() != '\0', "Storage failure had no explanation");
        return;
    }
    throw std::runtime_error(problem);
}

struct TestFolder {
    fs::path path = fs::current_path() / ("storage-smoke-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TestFolder() { require(fs::create_directory(path), "Test directory already exists"); }
    ~TestFolder() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};

void write(const fs::path& name, const std::string& bytes) {
    fs::create_directories(name.parent_path());
    std::ofstream out(name, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    require(out.good(), "Test file creation failed");
}

const saga::GameFile& find(const saga::GameFiles& files, const char* wanted) {
    for (const auto& file : files.files) {
        auto relative = file.path.generic_string();
        for (char& c : relative) if (c >= 'A' && c <= 'Z') c = char(c + 'a' - 'A');
        if (relative == wanted) return file;
    }
    throw std::runtime_error(std::string("Missing game-relative file ") + wanted);
}

void checkStream(const saga::GameFile& file, const std::string& expected) {
    const auto size = static_cast<std::streamoff>(expected.size());
    auto stream = file.open();
    require(stream && stream->good(), "Opening simulated BIF failed");
    auto& in = *stream;
    auto read = [&](std::streamoff offset, std::size_t count) {
        require(in.tellg() == std::streampos(offset), "Unexpected position before read");
        std::string got(count, '\0');
        in.read(got.data(), static_cast<std::streamsize>(count));
        require(in.good() && in.gcount() == static_cast<std::streamsize>(count),
                "Short in-bounds read");
        require(expected.compare(static_cast<std::size_t>(offset), count, got) == 0,
                "WinRT stream returned wrong bytes");
        require(in.tellg() == std::streampos(offset + static_cast<std::streamoff>(count)),
                "Unexpected position after read");
    };

    in.seekg(0, std::ios::end);
    require(in.tellg() == std::streampos(size), "BIF length mismatch");
    in.seekg(0, std::ios::beg);
    in.seekg(-1, std::ios::beg);
    require(in.fail(), "Negative seek accepted");
    in.clear();
    in.seekg(0, std::ios::beg);
    read(0, 13);
    require(in.peek() == std::char_traits<char>::to_int_type(expected[13]), "Bad buffered peek");
    in.seekg(-9, std::ios::cur);
    read(4, 43);
    in.seekg(65530 - 47, std::ios::cur);
    read(65530, 41);
    in.seekg(std::streampos(4093));
    read(4093, 2 * 1024 * 1024 + 31);
    in.seekg(-27, std::ios::end);
    read(size - 27, 23);
    char tail[8]{};
    in.read(tail, sizeof tail);
    require(in.eof() && in.gcount() == 4 &&
            expected.compare(expected.size() - 4, 4, tail, 4) == 0, "Bad EOF handling");
    in.clear();
    in.seekg(1024 * 1024 - 5, std::ios::beg);
    read(1024 * 1024 - 5, 17);
    // A second archive cursor must not affect the first one.
    auto other = file.open();
    require(other && other->get() == std::char_traits<char>::to_int_type(expected[0]),
            "Independent stream did not start at byte zero");
    read(1024 * 1024 + 12, 11);
}

// One uncompressed synthetic file with the standard CRC32 test vector.
std::string syntheticPack() {
    const std::string name="KOTOR1/Data/campaign.k1s";
    const auto size=static_cast<std::uint32_t>(name.size());
    std::string local(30,0),central(46,0),end(22,0);
    auto put=[](std::string& buffer,std::size_t at,std::uint32_t value,unsigned count=4) {
        for(unsigned i=0;i<count;++i)buffer.at(at+i)=static_cast<char>(value>>(8*i));
    };
    put(local,0,0x04034b50);put(local,4,20,2);
    put(local,14,0xcbf43926u);put(local,18,9);put(local,22,9);put(local,26,size,2);
    put(central,0,0x02014b50);put(central,4,20,2);
    central.replace(6,22,local,4,22);
    put(central,28,size,2);
    put(end,0,0x06054b50);put(end,8,1,2);put(end,10,1,2);
    put(end,12,46+size);put(end,16,39+size);
    return local+name+"123456789"+central+name+end;
}

void checkInternal(const fs::path& state) {
    const auto game=state/"KOTOR1";
    const auto zip=game/"KOTOR1_Prologue.zip";
    const auto copy=game/"KOTOR1_Prologue (1).ZIP.bin";
    const auto bytes=syntheticPack();
    write(state/"KOTOR2"/zip.filename(),bytes);
    require(internalPrologueFixture(state).files.empty(),"Internal source crossed game folders");
    auto check=[&] {
        const auto files=internalPrologueFixture(state);
        auto stream=find(files,"data/campaign.k1s").open();
        std::string text;
        require(stream && std::getline(*stream,text) && text=="123456789","Bad internal ZIP view");
    };
    write(zip,bytes);
    check();
    write(zip,"unfinished");
    expectFailure([&] {internalPrologueFixture(state);},"Short internal ZIP was accepted");
    write(copy,bytes);
    check();
    fs::remove(zip);
    fs::rename(copy,state/zip.filename());
    check();
    std::cout << "Internal ZIP direct lookup, partial upload, duplicate and root fallback passed\n";
}

void run() {
    kotor::xbox::UsbApartment apartment;
    TestFolder scratch;
    checkInternal(scratch.path/"LocalState");
    const auto empty = scratch.path / "empty";
    const auto drive = scratch.path / "second drive";
    const auto game = drive / "KOTOR1";
    const std::vector<fs::path> drives{empty, drive};
    write(empty / "KOTOR1" / "unrelated.txt", "ignore");
    write(empty / "KOTOR1" / "Other" / "skip.mdl", "ignore");
    write(empty / "KOTOR1" / "Data" / "nested" / "skip.bif", "ignore");
    write(drive / "wrong-location.wok", "ignore");
    expectFailure([] { usbFixture({}, 1); }, "No drives should fail");
    expectFailure([&] { usbFixture(drives, 1); }, "Unsupported files selected a drive");

    std::string bytes(3 * 1024 * 1024 + 97, '\0');
    for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = char((i * 37 + (i >> 8) * 29 + (i >> 16) * 13) & 255);
    write(game / "Data" / "models.BIF", bytes);
    write(game / "CHITIN.KEY", "key");
    write(game / "Rooms" / "floor.wok", "walk");
    write(game / "ignored.key", "ignore");
    std::string tga(21, '\0');
    tga[2] = 2; tga[12] = tga[14] = 1; tga[16] = 24;
    tga[18] = 12; tga[19] = 34; tga[20] = 56;
    write(game / "Override" / "test.TGA", tga);
    write(game / "TexturePacks" / "second.tga", tga);
    expectFailure([&] { usbFixture(drives, 2); }, "KOTOR2 selected KOTOR1 files");
    auto files = usbFixture(drives, 1);
    require(files.files.size() == 5, "Unexpected directory filtering");
    find(files, "chitin.key");
    find(files, "rooms/floor.wok");
    find(files, "override/test.tga");
    find(files, "texturepacks/second.tga");
    const auto& archive = find(files, "data/models.bif");
    checkStream(archive, bytes);
    saga::TextureLibrary library;
    const auto preview = library.scan(files, 1);
    require(!preview.calibration && preview.count == 2 && preview.image.width == 1 &&
            preview.image.height == 1 &&
            preview.image.rgba == std::vector<std::uint8_t>{56, 34, 12, 255},
            "Texture library could not decode a WinRT-backed TGA");

    // Close all streams first, then remove only our generated game directory.
    fs::remove_all(game);
    expectFailure([&] { usbFixture(drives, 1); }, "Removed folder still detected");
    expectFailure([&] { archive.open(); }, "Stale file reopened after removal");
    write(game / "Data" / "models.BIF", "new");
    const auto again = usbFixture(drives, 1);
    auto fresh = find(again, "data/models.bif").open();
    std::string payload;
    require(fresh && std::getline(*fresh, payload) && payload == "new",
            "Rescan did not open the replacement file");
    write(empty / "KOTOR1" / "first.mdx", "first drive");
    const auto primary = usbFixture(drives, 1);
    require(primary.files.size() == 1, "Multiple matching drive catalogs were merged");
    find(primary, "first.mdx");
    write(empty / "KOTOR2" / "other.mdl", "second game");
    const auto otherGame = usbFixture(drives, 2);
    require(otherGame.files.size() == 1, "Game folders were mixed");
    find(otherGame, "other.mdl");
    std::cout << "WinRT folder selection, random reads, TGA, removal and reconnect passed\n";
}
}

int main() {
    try { run(); }
    catch (const std::exception& e) {
        std::cerr << "Windows storage smoke test failed. " << e.what() << '\n';
        return 1;
    }
    return 0;
}
