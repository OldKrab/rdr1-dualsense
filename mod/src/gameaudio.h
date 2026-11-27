// The game's own sounds (AWC banks from lml sound mods) - port of tools/trigger_lab/gameaudio.
#pragma once

#include "common.h"
#include "rdr1_archive.h"

#include <atomic>
#include <map>
#include <thread>

namespace dsr1 {

struct GameSound {
    std::string bank;
    std::string key;                 // "0x0123ABCD" of the first stream (matches the lab's labels)
    std::vector<uint32_t> ids;
    int rate = 48000;
    std::vector<float> left, right;  // right empty = mono
    std::string auto_role;
    float seconds() const { return (left.empty() || rate <= 0) ? 0.f : float(left.size()) / rate; }
    std::vector<float> mono() const;
};

class GameAudio {
public:
    ~GameAudio() {
        if (rdr1_opener_.joinable()) rdr1_opener_.join();
    }
    void discover(const fs::path& game_dir, const fs::path& labels_json);
    bool has_bank(const std::string& bank) const {
        std::lock_guard<std::recursive_mutex> l(mu_);
        return paths_.count(bank) != 0 || game_paths_.count(bank) != 0 || rdr1_shots_.count(bank) != 0;
    }
    size_t bank_count(bool weapons_only) const;
    std::vector<std::string> game_files() const;     // what to preload from the game's archives
    const std::vector<GameSound>& sounds(const std::string& bank);
    std::vector<const GameSound*> variants(const std::string& bank, const std::string& role);
    std::string role(const GameSound& s) const;

private:
    std::vector<GameSound> load(const std::string& bank);
    // Red Dead Redemption: each weapon's shot as the game plays it - all layers of its shot sound mixed, read from
    // game\audio_d11generic.rpf (data/rdr1_shots.json: tools/audio/make_shot_table.py). Bank "rdr1_weapon_<index>".
    std::vector<GameSound> load_rdr1_shot(const std::string& bank);
    std::map<std::string, std::string> rdr1_shots_;   // bank -> its layers (JSON text)
    fs::path rdr1_game_dir_;
    std::string rdr1_archive_name_;
    rdr1::Archive rdr1_archive_;
    std::atomic<int> rdr1_state_{0};   // the archive: 0 not opened, 1 opening (in the background), 2 open, 3 failed
    std::thread rdr1_opener_;
    std::map<std::string, fs::path> paths_;          // loose banks of LML sound mods: what the game plays then
    std::map<std::string, std::vector<std::string>> game_paths_;   // the rest: the game's own archives (game_files)
    std::map<std::string, std::vector<GameSound>> cache_;
    std::map<std::string, std::string> labels_;
    mutable std::recursive_mutex mu_;
};

}  // namespace dsr1
