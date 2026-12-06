// Durable transaction store (portable C++ — unit-tested on any platform).
//  * atomic save (temp file + rename), previous good file kept as <file>.bak
//  * FNV-1a checksum over the transaction list; mismatch => treated as corrupt
//  * a corrupt file is NEVER overwritten: it is renamed to <file>.corrupt-<time> and the .bak is tried
//  * pruning only ever removes finished entries (reverted / failed / rolledback / finished); applied + pending are kept forever
#pragma once
#include "json.hpp"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>
#include <system_error>

namespace bc {

class TxStore {
public:
    enum class LoadResult { Fresh, Ok, MigratedLegacy, RecoveredFromBackup, Corrupt };
    static constexpr size_t kMaxEntries = 300;

    explicit TxStore(std::filesystem::path file) : file_(std::move(file)) {}

    LoadResult load() {
        txs_ = Json::array(); lastError.clear();
        namespace fs = std::filesystem; std::error_code ec;
        const bool hasMain = fs::exists(file_, ec), hasBak = fs::exists(bak(), ec);
        if (!hasMain && !hasBak) return LoadResult::Fresh;
        if (hasMain) {
            Json t; bool legacy = false;
            if (readDoc(file_, t, legacy)) { txs_ = t; return legacy ? LoadResult::MigratedLegacy : LoadResult::Ok; }
            // never overwrite a damaged file: set it aside for inspection
            fs::path aside = file_; aside += ".corrupt-" + std::to_string(static_cast<long long>(std::time(nullptr)));
            fs::rename(file_, aside, ec);
            lastError = "history file failed integrity check; preserved as " + aside.filename().string();
        }
        Json b; bool legacy = false;
        if (hasBak && readDoc(bak(), b, legacy)) { txs_ = b; return LoadResult::RecoveredFromBackup; }
        return hasMain ? LoadResult::Corrupt : LoadResult::Fresh;
    }

    bool save() {
        namespace fs = std::filesystem; std::error_code ec;
        prune();
        Json doc = Json::object();
        doc.set("version", 2); doc.set("checksum", checksum(txs_.dump())); doc.set("txs", txs_);
        const std::string text = doc.dump();
        // keep the previous *valid* file as .bak
        if (fs::exists(file_, ec)) { Json t; bool lg = false; if (readDoc(file_, t, lg)) fs::copy_file(file_, bak(), fs::copy_options::overwrite_existing, ec); }
        fs::path tmp = file_; tmp += ".tmp";
        {
            std::ofstream f(tmp.c_str(), std::ios::binary | std::ios::trunc);
            if (!f) { lastError = "cannot open temp file"; return false; }
            f.write(text.data(), static_cast<std::streamsize>(text.size())); f.flush();
            if (!f) { lastError = "write failed"; fs::remove(tmp, ec); return false; }
        }
        fs::rename(tmp, file_, ec);
        if (ec) { lastError = "rename failed: " + ec.message(); fs::remove(tmp, ec); return false; }
        lastError.clear(); return true;
    }

    void push(Json tx) { txs_.push(std::move(tx)); }
    bool popLast() { return txs_.popBack(); }
    size_t size() const { return txs_.size(); }
    const Json& at(size_t i) const { return txs_.at(i); }

    int indexOf(const std::string& txid) const {
        for (size_t i = 0; i < txs_.size(); ++i) if (txs_.at(i).getString("tx") == txid) return static_cast<int>(i);
        return -1;
    }
    bool setField(const std::string& txid, const std::string& key, Json v) {
        int i = indexOf(txid); if (i < 0) return false;
        txs_.mutAt(static_cast<size_t>(i)).set(key, std::move(v)); return true;
    }
    int findLatest(const std::string& tweak, const std::string& status) const {
        for (size_t i = txs_.size(); i-- > 0;) {
            const Json& t = txs_.at(i);
            if (t.getString("tweak") == tweak && t.getString("status") == status) return static_cast<int>(i);
        }
        return -1;
    }
    std::vector<std::string> withStatus(const std::string& status) const {
        std::vector<std::string> r;
        for (size_t i = 0; i < txs_.size(); ++i) if (txs_.at(i).getString("status") == status) r.push_back(txs_.at(i).getString("tx"));
        return r;
    }

    static std::string checksum(const std::string& s) {   // FNV-1a 64-bit
        unsigned long long h = 1469598103934665603ULL;
        for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
        char b[20]; std::snprintf(b, sizeof b, "%016llx", h); return b;
    }

    std::string lastError;

private:
    std::filesystem::path file_;
    Json txs_ = Json::array();
    std::filesystem::path bak() const { std::filesystem::path b = file_; b += ".bak"; return b; }

    static bool readDoc(const std::filesystem::path& p, Json& out, bool& legacy) {
        std::ifstream f(p.c_str(), std::ios::binary); if (!f) return false;
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        Json d; if (!Json::parse(text, d, 16u << 20)) return false;
        if (d.isArray()) { out = d; legacy = true; return true; }              // v0.2.x format (no checksum)
        if (!d.isObject()) return false;
        const Json* txs = d.find("txs"); if (!txs || !txs->isArray()) return false;
        if (d.getString("checksum") != checksum(txs->dump())) return false;
        out = *txs; legacy = false; return true;
    }
    void prune() {
        if (txs_.size() <= kMaxEntries) return;
        size_t drop = txs_.size() - kMaxEntries; Json keep = Json::array();
        for (size_t i = 0; i < txs_.size(); ++i) {
            const Json& t = txs_.at(i); const std::string st = t.getString("status");
            const bool finished = (st == "reverted" || st == "failed" || st == "rolledback" || st == "finished");   // "finished" = completed benchmark runs
            if (drop > 0 && finished) { --drop; continue; }
            keep.push(t);
        }
        txs_ = keep;
    }
};

} // namespace bc
