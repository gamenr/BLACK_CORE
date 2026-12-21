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
#include <algorithm>
#include <system_error>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace bc {

class TxStore {
public:
    enum class LoadResult { Fresh, Ok, MigratedLegacy, RecoveredFromBackup, Corrupt };
    static constexpr size_t kMaxEntries = 300;

    explicit TxStore(std::filesystem::path file) : file_(std::move(file)) {}

    LoadResult load() {
        txs_ = Json::array(); lastError.clear(); writable_ = true;
        namespace fs = std::filesystem; std::error_code ec;
        const bool hasMain = fs::exists(file_, ec);
        if (ec) { writable_ = false; lastError = "cannot inspect history path: " + ec.message(); return LoadResult::Corrupt; }
        ec.clear();
        const bool hasBak = fs::exists(bak(), ec);
        if (ec) { writable_ = false; lastError = "cannot inspect history backup: " + ec.message(); return LoadResult::Corrupt; }
        if (!hasMain && !hasBak) return LoadResult::Fresh;
        if (hasMain) {
            Json t; bool legacy = false;
            if (readDoc(file_, t, legacy)) { txs_ = t; return legacy ? LoadResult::MigratedLegacy : LoadResult::Ok; }
            // Preserve damaged evidence before attempting recovery. If this fails, fail closed.
            fs::path aside = file_; aside += ".corrupt-" + std::to_string(static_cast<long long>(std::time(nullptr)));
            ec.clear(); fs::rename(file_, aside, ec);
            if (ec) { writable_ = false; lastError = "cannot preserve corrupt history: " + ec.message(); return LoadResult::Corrupt; }
            lastError = "history file failed integrity check; preserved as " + aside.filename().string();
        }
        Json b; bool legacy = false;
        if (hasBak && readDoc(bak(), b, legacy)) { txs_ = b; return LoadResult::RecoveredFromBackup; }
        writable_ = false;
        if (lastError.empty()) lastError = "no valid history or backup exists";
        return LoadResult::Corrupt;
    }

    bool save() {
        namespace fs = std::filesystem; std::error_code ec;
        if (!writable_) { lastError = "history is corrupt; writes are disabled until manual recovery"; return false; }
        prune();
        Json doc = Json::object();
        doc.set("version", 2); doc.set("checksum", checksum(txs_.dump())); doc.set("txs", txs_);
        const std::string text = doc.dump();
        // Preserve the last known-good copy. Do not proceed if this safety copy fails.
        ec.clear();
        const bool exists = fs::exists(file_, ec);
        if (ec) { lastError = "cannot inspect current history: " + ec.message(); return false; }
        if (exists) {
            Json old; bool legacy = false;
            if (!readDoc(file_, old, legacy)) { lastError = "refusing to replace invalid history"; writable_ = false; return false; }
            ec.clear();
            fs::copy_file(file_, bak(), fs::copy_options::overwrite_existing, ec);
            if (ec) { lastError = "cannot preserve history backup: " + ec.message(); return false; }
        }
        fs::path tmp = file_; tmp += ".tmp";
#ifdef _WIN32
        HANDLE temp = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (temp == INVALID_HANDLE_VALUE) { lastError = "cannot open temp file: " + std::to_string(GetLastError()); return false; }
        size_t offset = 0; bool writeOk = true;
        while (offset < text.size()) {
            const DWORD chunk = static_cast<DWORD>((std::min)(text.size() - offset, static_cast<size_t>(1u << 20)));
            DWORD written = 0;
            if (!WriteFile(temp, text.data() + offset, chunk, &written, nullptr) || written != chunk) { writeOk = false; break; }
            offset += written;
        }
        if (writeOk && !FlushFileBuffers(temp)) writeOk = false;
        const DWORD writeError = writeOk ? ERROR_SUCCESS : GetLastError();
        CloseHandle(temp);
        if (!writeOk) { lastError = "temp file write/flush failed: " + std::to_string(writeError); fs::remove(tmp, ec); return false; }
#else
        {
            std::ofstream f(tmp.c_str(), std::ios::binary | std::ios::trunc);
            if (!f) { lastError = "cannot open temp file"; return false; }
            f.write(text.data(), static_cast<std::streamsize>(text.size())); f.flush();
            if (!f) { lastError = "write failed"; f.close(); fs::remove(tmp, ec); return false; }
        }
#endif
#ifdef _WIN32
        if (!MoveFileExW(tmp.c_str(), file_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            lastError = "atomic replace failed: " + std::to_string(GetLastError()); fs::remove(tmp, ec); return false;
        }
#else
        fs::rename(tmp, file_, ec);
        if (ec) { lastError = "rename failed: " + ec.message(); fs::remove(tmp, ec); return false; }
#endif
        lastError.clear(); return true;
    }

    bool writable() const { return writable_; }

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
    bool writable_ = true;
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
