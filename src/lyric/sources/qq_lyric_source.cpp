#include "lyric/sources/qq_lyric_source.h"

#include "lyric/lrc_parser.h"
#include "lyric/lyric_http.h"
#include "lyric/qrc_decoder.h"
#include "util/base64.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <unordered_set>

namespace lyric_detail {
namespace {

void deduplicateQqCandidates(std::vector<QqCandidate>& candidates) {
    std::unordered_set<std::string> seen;
    std::vector<QqCandidate> unique;
    unique.reserve(candidates.size());
    for (auto& candidate : candidates) {
        const std::string id = !candidate.songmid.empty()
                                   ? "mid:" + candidate.songmid
                                   : "id:" + candidate.songid;
        if (candidate.songmid.empty() && candidate.songid.empty())
            continue;
        if (!seen.insert(id).second)
            continue;
        unique.push_back(std::move(candidate));
    }
    candidates = std::move(unique);
}

} // namespace

bool searchQqSongs(CURL* curl, const std::wstring& query, std::vector<QqCandidate>& out,
                   const LyricRequest* request, const std::atomic<bool>* cancel, long timeoutMs) {
    out.clear();
    const std::string keyword = toUtf8(query);
    char* esc = curl_easy_escape(curl, keyword.c_str(), static_cast<int>(keyword.size()));
    const std::string url = "https://c.y.qq.com/soso/fcgi-bin/client_search_cp?w=" +
                            std::string(esc ? esc : "") + "&n=10&p=1&format=json&new_json=1";
    if (esc)
        curl_free(esc);

    std::string body;
    if (!httpGet(curl, url, "https://y.qq.com/", body, request, nullptr, nullptr, cancel,
                 timeoutMs))
        return false;
    try {
        auto j = nlohmann::json::parse(body, nullptr, false);
        if (j.is_discarded())
            return false;
        auto& list = j["data"]["song"]["list"];
        if (!list.is_array())
            return false;
        for (auto& s : list) {
            QqCandidate c;
            c.songmid = s.value("mid", s.value("songmid", ""));
            if (s.contains("id"))
                c.songid = jsonString(s["id"]);
            if (c.songid.empty() && s.contains("songid"))
                c.songid = jsonString(s["songid"]);
            c.albummid = s.value("album", nlohmann::json::object())
                             .value("mid", s.value("albummid", ""));
            c.name = toWide(s.value("name", s.value("songname", "")));
            std::wstring singers;
            if (s["singer"].is_array()) {
                for (auto& sg : s["singer"]) {
                    if (!singers.empty())
                        singers += L'/';
                    singers += toWide(sg.value("name", ""));
                }
            }
            c.singer = singers;
            c.intervalMs = static_cast<int64_t>(s.value("interval", 0)) * 1000;
            if (!c.songmid.empty() || !c.songid.empty())
                out.push_back(std::move(c));
        }
        return true;
    } catch (const nlohmann::json::exception&) {
        out.clear();
        return false;
    }
}

std::vector<std::pair<int, const QqCandidate*>> rankQqCandidates(
    const MatchQuery& q, std::vector<QqCandidate>& candidates) {
    deduplicateQqCandidates(candidates);
    const PreparedMatchQuery prepared = prepareMatchQuery(q);
    std::vector<std::pair<int, const QqCandidate*>> ranked;
    for (const auto& candidate : candidates) {
        const int score =
            scoreCandidate(prepared, candidate.name, candidate.singer, candidate.intervalMs);
        if (score >= kScoreThreshold)
            ranked.push_back({score, &candidate});
    }
    std::stable_sort(ranked.begin(), ranked.end(),
                     [](const auto& left, const auto& right) { return left.first > right.first; });
    return ranked;
}

bool downloadQqQrc(CURL* curl, const std::string& songid, std::vector<LyricLine>& out,
                   const LyricRequest* request, const std::atomic<bool>* cancel, long timeoutMs) {
    if (songid.empty())
        return false;
    std::string body;
    const std::string url = "https://c.y.qq.com/qqmusic/fcgi-bin/lyric_download.fcg"
                            "?musicid=" + songid + "&version=15&miniversion=82&lrctype=4";
    if (!httpGet(curl, url, "https://c.y.qq.com/", body, request, nullptr, nullptr, cancel,
                 timeoutMs))
        return false;
    const std::string encrypted = xmlInnerText(body, "content");
    if (encrypted.empty())
        return false;
    return decodeQrcLyrics(encrypted, out);
}

bool downloadQqLrc(CURL* curl, const std::string& songmid, std::vector<LyricLine>& out,
                   const LyricRequest* request, const std::atomic<bool>* cancel, long timeoutMs) {
    const std::string url = "https://c.y.qq.com/lyric/fcgi-bin/fcg_query_lyric_new.fcg?songmid=" +
                            songmid + "&g_tk=5381&format=json&nobase64=0";
    std::string body;
    if (!httpGet(curl, url, "https://y.qq.com/portal/player.html", body, request, nullptr, nullptr,
                 cancel, timeoutMs))
        return false;

    std::string lrc;
    std::string trans;
    std::string roma;
    try {
        auto j = nlohmann::json::parse(body, nullptr, false);
        if (j.is_discarded() || j.value("retcode", -1) != 0)
            return false;
        lrc = base64Decode(j.value("lyric", std::string()));
        trans = base64Decode(j.value("trans", std::string()));
        roma = base64Decode(j.value("roma", std::string()));
    } catch (const nlohmann::json::exception&) {
        return false;
    }
    if (lrc.empty())
        return false;
    out = parseLrcText(lrc);
    if (!trans.empty())
        attachSecondary(out, parseLrcText(trans), true);
    if (!roma.empty())
        attachSecondary(out, parseLrcText(roma), false);
    return !out.empty();
}

void attachQqSecondary(CURL* curl, const std::string& songmid, std::vector<LyricLine>& out,
                       const LyricRequest* request, const std::atomic<bool>* cancel,
                       long timeoutMs) {
    if (songmid.empty() || out.empty())
        return;
    std::vector<LyricLine> qqLines;
    if (!downloadQqLrc(curl, songmid, qqLines, request, cancel, timeoutMs))
        return;
    std::vector<LyricLine> trans;
    std::vector<LyricLine> roma;
    for (const auto& line : qqLines) {
        if (!line.translation.empty())
            trans.push_back({line.ms, line.translation});
        if (!line.romanization.empty())
            roma.push_back({line.ms, line.romanization});
    }
    attachSecondary(out, trans, true);
    attachSecondary(out, roma, false);
}

void fillQqSongInfo(CURL* curl, const std::wstring& title, const std::wstring& artist,
                    int64_t durationMs, SongInfo& info, const LyricRequest* request,
                    const std::atomic<bool>* cancel, long timeoutMs, size_t maxVariants) {
    const MatchQuery q{title, artist, durationMs, extractVersionTags(title)};
    std::unordered_set<std::wstring> searched;
    size_t tried = 0;
    for (const auto& variant : buildSearchVariants(q)) {
        if ((request && request->cancelled()) || (cancel && cancel->load()))
            return;
        if (maxVariants > 0 && tried >= maxVariants)
            return;
        const std::wstring keyword = makeSearchQuery(variant);
        if (!searched.insert(keyword).second)
            continue;
        ++tried;
        std::vector<QqCandidate> cands;
        if (!searchQqSongs(curl, keyword, cands, request, cancel, timeoutMs))
            continue;
        const auto ranked = rankQqCandidates(q, cands);
        if (!ranked.empty()) {
            const QqCandidate* best = ranked.front().second;
            info.songmid = toWide(best->songmid);
            info.albummid = toWide(best->albummid);
            return;
        }
    }
}

bool fetchQqSongIntro(CURL* curl, const std::wstring& title, const std::wstring& artist,
                      int64_t durationMs, QqSongIntro& out, const std::atomic<bool>* cancel,
                      long timeoutMs) {
    out = {};
    if (!curl || title.empty() || (cancel && cancel->load()))
        return false;
    // 歌曲简介只在新版检索接口的结果中提供；GET 方式以 data 参数传入请求体。
    nlohmann::json request;
    request["comm"] = {{"ct", "19"}, {"cv", "1859"}, {"uin", "0"}};
    request["req"] = {{"module", "music.search.SearchCgiService"},
                      {"method", "DoSearchForQQMusicDesktop"},
                      {"param",
                       {{"query", toUtf8(artist.empty() ? title : title + L" " + artist)},
                        {"num_per_page", 5},
                        {"page_num", 1},
                        {"search_type", 0}}}};
    const std::string data = request.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    char* esc = curl_easy_escape(curl, data.c_str(), static_cast<int>(data.size()));
    const std::string url =
        "https://u.y.qq.com/cgi-bin/musicu.fcg?data=" + std::string(esc ? esc : "");
    if (esc)
        curl_free(esc);
    std::string body;
    if (!httpGet(curl, url, "https://y.qq.com/", body, nullptr, nullptr, nullptr, cancel,
                 timeoutMs))
        return false;
    try {
        const auto j = nlohmann::json::parse(body, nullptr, false);
        if (j.is_discarded() || !j.contains("req") || j["req"].value("code", -1) != 0)
            return false;
        const auto& list = j["req"]["data"]["body"]["song"]["list"];
        if (!list.is_array())
            return false;
        const MatchQuery q{title, artist, durationMs, extractVersionTags(title)};
        int bestScore = kScoreThreshold - 1;
        for (const auto& s : list) {
            std::wstring singers;
            if (s.contains("singer") && s["singer"].is_array()) {
                for (const auto& sg : s["singer"]) {
                    if (!singers.empty())
                        singers += L'/';
                    singers += toWide(sg.value("name", ""));
                }
            }
            const int64_t intervalMs = static_cast<int64_t>(s.value("interval", 0)) * 1000;
            const int score =
                scoreCandidate(q, toWide(s.value("name", "")), singers, intervalMs);
            if (score <= bestScore)
                continue;
            const auto album = s.value("album", nlohmann::json::object());
            QqSongIntro intro;
            intro.subtitle = toWide(s.value("subtitle", ""));
            if (intro.subtitle.empty())
                intro.subtitle = toWide(album.value("subtitle", ""));
            intro.album = toWide(album.value("name", ""));
            bestScore = score;
            out = std::move(intro);
        }
        return bestScore >= kScoreThreshold;
    } catch (const nlohmann::json::exception&) {
        out = {};
        return false;
    }
}

} // namespace lyric_detail
