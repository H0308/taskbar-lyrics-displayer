#include "lyric/ai_secondary_lyric.h"

#include "logging/runtime_logger.h"
#include "lyric/lyric_http.h"
#include "util/credential_store.h"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>

namespace {

using json = nlohmann::json;

constexpr wchar_t kApiKeyTarget[] = L"QQMusicLyric.AiSecondary.ApiKey";
constexpr char kUserAgent[] = "QQMusicLyric-AiSecondary";
constexpr long kConnectTimeoutMs = 10000;
constexpr long kRequestTimeoutMs = 120000;
constexpr int kCacheVersion = 1;

enum class LyricScript { None, Chinese, Japanese, Korean, Latin, Other };

LyricScript detectScript(const std::vector<LyricLine>& lines) {
    size_t han = 0;
    size_t kana = 0;
    size_t hangul = 0;
    size_t latin = 0;
    size_t other = 0;
    for (const auto& line : lines) {
        for (const wchar_t c : line.text) {
            if ((c >= 0x3040 && c <= 0x30FF && c != 0x30FB) || (c >= 0x31F0 && c <= 0x31FF))
                ++kana;
            else if ((c >= 0xAC00 && c <= 0xD7AF) || (c >= 0x1100 && c <= 0x11FF) ||
                     (c >= 0x3130 && c <= 0x318F))
                ++hangul;
            else if ((c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) ||
                     (c >= 0xF900 && c <= 0xFAFF))
                ++han;
            else if ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
                     (c >= 0x00C0 && c <= 0x024F && c != 0x00D7 && c != 0x00F7))
                ++latin;
            else if ((c >= 0x0370 && c <= 0x052F) || (c >= 0x0590 && c <= 0x06FF) ||
                     (c >= 0x0E00 && c <= 0x0E7F))
                ++other;
        }
    }
    const size_t total = han + kana + hangul + latin + other;
    if (total == 0)
        return LyricScript::None;
    if (hangul >= 3 && hangul * 5 >= total)
        return LyricScript::Korean;
    if (kana >= 3 && kana * 10 >= han + kana)
        return LyricScript::Japanese;
    if (han * 2 >= total)
        return LyricScript::Chinese;
    return latin >= other ? LyricScript::Latin : LyricScript::Other;
}

uint64_t fnv1a(uint64_t hash, const std::wstring& text) {
    for (const wchar_t c : text) {
        hash ^= static_cast<uint16_t>(c);
        hash *= 1099511628211ull;
    }
    hash ^= 0x0A;
    hash *= 1099511628211ull;
    return hash;
}

constexpr uint64_t kFnvOffset = 14695981039346656037ull;

std::wstring trimmed(const std::wstring& value) {
    const size_t begin = value.find_first_not_of(L" \t\r\n\u3000");
    if (begin == std::wstring::npos)
        return {};
    const size_t end = value.find_last_not_of(L" \t\r\n\u3000");
    return value.substr(begin, end - begin + 1);
}

const char* languageCode(AiTargetLanguage language) {
    switch (language) {
    case AiTargetLanguage::TraditionalChinese:
        return "zh-Hant";
    case AiTargetLanguage::English:
        return "en";
    default:
        return "zh-Hans";
    }
}

const char* languageName(AiTargetLanguage language) {
    switch (language) {
    case AiTargetLanguage::TraditionalChinese:
        return "繁體中文";
    case AiTargetLanguage::English:
        return "English";
    default:
        return "简体中文";
    }
}

// 方言版本输出该方言的汉字书面表达；英文目标下方言按简体书写。
bool outputsChinese(AiTargetLanguage language, AiTranslationStyle style) {
    return language != AiTargetLanguage::English || isDialectTranslationStyle(style);
}

std::string dialectInstruction(AiTranslationStyle style) {
    switch (style) {
    case AiTranslationStyle::Cantonese:
        return "粤语（广东话）口语表达：使用地道的粤语书面用字（如嘅、咗、唔、佢、喺、啲），"
               "符合粤语语序和习惯说法";
    case AiTranslationStyle::Northeastern:
        return "东北话口语表达：以普通话为基础，自然融入东北方言常用词汇和语气（如啥、咋、嘎哈、"
               "唠嗑、贼、老），保持口语化但不要生硬堆砌";
    case AiTranslationStyle::Shanghainese:
        return "上海话口语表达：使用上海话常用词汇和通行写法（如阿拉、侬、伊、个、勿、老），"
               "避免生僻本字和拼音";
    case AiTranslationStyle::Hokkien:
        return "闽南语（台语）口语表达：使用闽南语常用汉字写法（如阮、恁、伊、毋、袂、佮、啥物），"
               "避免生僻本字、白话字罗马拼音和注音";
    case AiTranslationStyle::Teochew:
        return "潮汕话口语表达：使用潮汕话常用汉字写法（如我人、汝、伊、唔、个、物、乜），"
               "避免生僻本字和拼音";
    case AiTranslationStyle::Jinan:
        return "山东济南话口语表达：使用济南方言常用词汇和语气（如俺、恁、啥、咋、杠赛来、草鸡、"
               "夜来），带出济南话的说话味道，避免生僻本字和拼音";
    case AiTranslationStyle::Chengdu:
        return "四川成都话口语表达：使用成都方言常用词汇和语气（如啥子、咋个、巴适、安逸、莫得、"
               "要得、晓得），避免生僻本字和拼音";
    case AiTranslationStyle::Wuhan:
        return "湖北武汉话口语表达：使用武汉方言常用词汇和语气（如么样、么斯、冇得、蛮、伢、"
               "晓得），避免生僻本字和拼音";
    case AiTranslationStyle::Changsha:
        return "湖南长沙话口语表达：使用长沙方言常用词汇和语气（如么子、冇得、咯、啰、霸得蛮、"
               "策），避免生僻本字和拼音";
    case AiTranslationStyle::Hefei:
        return "安徽合肥话口语表达：使用合肥方言常用词汇和语气（如啥、么、可、得劲、"
               "照（行、可以）），避免生僻本字和拼音";
    default:
        return {};
    }
}

std::wstring cachePath(const AiSecondaryRequest& request, uint64_t hash) {
    if (request.cacheDir.empty())
        return {};
    wchar_t hex[17] = {};
    swprintf_s(hex, L"%016llx", static_cast<unsigned long long>(hash));
    std::wstring name = hex;
    if (request.kind == AiSecondaryKind::Translation)
        name += L"-translation-" + lyric_detail::toWide(languageCode(request.language)) + L"-" +
                lyric_detail::toWide(aiTranslationStyleCode(request.style));
    else
        name += L"-romanization";
    return request.cacheDir + L"\\" + name + L".json";
}

bool loadCache(const std::wstring& path, size_t lineCount, std::vector<std::wstring>& out) {
    try {
        std::ifstream file(std::filesystem::path(path), std::ios::binary);
        if (!file)
            return false;
        const json value = json::parse(file, nullptr, false);
        if (value.is_discarded() || !value.is_object() || value.value("version", 0) != kCacheVersion ||
            !value.contains("lines") || !value["lines"].is_array() ||
            value["lines"].size() != lineCount)
            return false;
        std::vector<std::wstring> lines;
        lines.reserve(lineCount);
        for (const auto& item : value["lines"]) {
            if (!item.is_string())
                return false;
            lines.push_back(lyric_detail::toWide(item.get<std::string>()));
        }
        out = std::move(lines);
        return true;
    } catch (...) {
        return false;
    }
}

void saveCache(const std::wstring& path, const AiSecondaryRequest& request,
               const std::vector<std::wstring>& lines) {
    try {
        std::filesystem::create_directories(std::filesystem::path(path).parent_path());
        json value;
        value["version"] = kCacheVersion;
        value["kind"] = request.kind == AiSecondaryKind::Translation ? "translation" : "romanization";
        if (request.kind == AiSecondaryKind::Translation) {
            value["language"] = languageCode(request.language);
            value["style"] = aiTranslationStyleCode(request.style);
        }
        value["model"] = lyric_detail::toUtf8(request.service.model);
        value["title"] = lyric_detail::toUtf8(request.title);
        value["artist"] = lyric_detail::toUtf8(request.artist);
        json array = json::array();
        for (const auto& line : lines)
            array.push_back(lyric_detail::toUtf8(line));
        value["lines"] = std::move(array);
        std::ofstream file(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
        file << value.dump(2, ' ', false, json::error_handler_t::replace);
    } catch (...) {
    }
}

size_t curlWrite(char* data, size_t size, size_t count, void* userdata) {
    auto* output = static_cast<std::string*>(userdata);
    const size_t total = size * count;
    output->append(data, total);
    return total;
}

int curlAbort(void* userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    const auto* shutdown = static_cast<const std::atomic<bool>*>(userdata);
    return shutdown && shutdown->load() ? 1 : 0;
}

struct HttpResponse {
    CURLcode curlResult = CURLE_FAILED_INIT;
    long statusCode = 0;
    std::string body;
};

// body 为空时发送 GET，否则以 JSON 发送 POST。
HttpResponse performRequest(const AiServiceConfig& service, const std::string& url,
                            const json* body, std::atomic<bool>& shutdown) {
    HttpResponse response;
    CURL* curl = curl_easy_init();
    if (!curl)
        return response;
    const std::string payload =
        body ? body->dump(-1, ' ', false, json::error_handler_t::replace) : std::string();
    const std::string authorization = "Authorization: Bearer " + lyric_detail::toUtf8(service.apiKey);
    curl_slist* headers = nullptr;
    if (body)
        headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, "Accept: application/json");
    headers = curl_slist_append(headers, authorization.c_str());
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    if (body) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE,
                         static_cast<curl_off_t>(payload.size()));
    }
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWrite);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response.body);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, kConnectTimeoutMs);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, kRequestTimeoutMs);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlAbort);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &shutdown);
    response.curlResult = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.statusCode);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return response;
}

HttpResponse postChatCompletion(const AiServiceConfig& service, const json& body,
                                std::atomic<bool>& shutdown) {
    return performRequest(service, ai_secondary::chatCompletionsUrl(service.baseUrl), &body,
                          shutdown);
}

std::wstring serverMessage(const std::string& body) {
    const json value = json::parse(body, nullptr, false);
    if (value.is_discarded() || !value.is_object() || !value.contains("error"))
        return {};
    const json& error = value["error"];
    std::string message;
    if (error.is_object() && error.contains("message") && error["message"].is_string())
        message = error["message"].get<std::string>();
    else if (error.is_string())
        message = error.get<std::string>();
    std::wstring text = lyric_detail::toWide(message);
    if (text.size() > 120)
        text = text.substr(0, 120) + L"…";
    return text;
}

// 连接或 HTTP 状态失败时返回面向用户的说明，成功时返回空字符串。
std::wstring transportError(const HttpResponse& response) {
    if (response.curlResult != CURLE_OK)
        return L"无法连接 AI 服务";
    if (response.statusCode < 200 || response.statusCode >= 300) {
        std::wstring reason;
        switch (response.statusCode) {
        case 401:
        case 403:
            reason = L"API Key 无效或没有权限";
            break;
        case 404:
            reason = L"接口地址或模型不存在";
            break;
        case 429:
            reason = L"请求过于频繁或额度不足";
            break;
        default:
            reason = L"AI 服务返回 HTTP " + std::to_wstring(response.statusCode);
            break;
        }
        const std::wstring detail = serverMessage(response.body);
        return detail.empty() ? reason : reason + L"：" + detail;
    }
    return {};
}

// 失败时返回面向用户的说明；成功时返回空字符串并输出回复正文。
std::wstring responseContent(const HttpResponse& response, std::string& content) {
    if (std::wstring error = transportError(response); !error.empty())
        return error;
    const json value = json::parse(response.body, nullptr, false);
    if (value.is_discarded() || !value.is_object() || !value.contains("choices") ||
        !value["choices"].is_array() || value["choices"].empty())
        return L"AI 服务返回内容无法识别";
    const json& choice = value["choices"][0];
    if (!choice.is_object() || !choice.contains("message") || !choice["message"].is_object())
        return L"AI 服务返回内容无法识别";
    const json& message = choice["message"];
    if (!message.contains("content") || !message["content"].is_string())
        return L"AI 服务没有返回内容";
    content = message["content"].get<std::string>();
    return {};
}

std::string systemPrompt(const AiSecondaryRequest& request) {
    const std::string format =
        "只输出 JSON 对象，格式为 {\"lines\":[{\"i\":行号,\"text\":\"结果\"}]}，"
        "必须包含输入中的全部行号，不要输出 Markdown 代码块或其他说明。";
    if (request.kind == AiSecondaryKind::Translation) {
        const std::string rules =
            "每行独立对应，不合并、不拆分、不添加解释。作词、作曲、编曲、制作人等署名信息行，";
        if (isDialectTranslationStyle(request.style)) {
            const std::string script = request.language == AiTargetLanguage::TraditionalChinese
                                           ? "繁体字"
                                           : "简体字";
            return "你是熟悉中国各地方言的歌词译者。把用户提供的每行歌词翻译成" +
                   dialectInstruction(request.style) + "，使用" + script +
                   "书写，译文贴合歌词语境和情绪，意思与原文一致。" + rules +
                   "以及原本就是中文的行，text 返回空字符串。" + format;
        }
        const std::string language = languageName(request.language);
        const std::string style =
            request.style == AiTranslationStyle::Poetic
                ? "富有诗意的译文：讲究意境、凝练和节奏感，可适度押韵，但不得偏离原意或增删内容"
                : "自然、准确的标准译文，贴合歌词语境";
        return "你是专业的歌词翻译。把用户提供的每行歌词翻译成" + language + "，给出" + style +
               "。" + rules + "以及原本就是" + language + "的行，text 返回空字符串。" + format;
    }
    return "你为歌词逐行标注罗马音：日语使用平文式罗马字（Hepburn），韩语使用国语罗马字表记法"
           "（Revised Romanization），音节或单词之间用空格分隔，只转写读音，不翻译含义，"
           "行内的英文单词保持原样。作词、作曲等署名信息行以及没有日语或韩语内容的行，"
           "text 返回空字符串。" + format;
}

void fetchFromService(const AiSecondaryRequest& request, const std::vector<size_t>& requested,
                      std::atomic<bool>& shutdown, AiSecondaryResult& result) {
    json input;
    input["title"] = lyric_detail::toUtf8(request.title);
    input["artist"] = lyric_detail::toUtf8(request.artist);
    json lines = json::array();
    for (const size_t index : requested) {
        json item;
        item["i"] = index;
        item["text"] = lyric_detail::toUtf8(request.lines[index]);
        lines.push_back(std::move(item));
    }
    input["lines"] = std::move(lines);

    json systemMessage;
    systemMessage["role"] = "system";
    systemMessage["content"] = systemPrompt(request);
    json userMessage;
    userMessage["role"] = "user";
    userMessage["content"] = input.dump(-1, ' ', false, json::error_handler_t::replace);
    json body;
    body["model"] = lyric_detail::toUtf8(request.service.model);
    body["messages"] = json::array();
    body["messages"].push_back(std::move(systemMessage));
    body["messages"].push_back(std::move(userMessage));

    const HttpResponse response = postChatCompletion(request.service, body, shutdown);
    result.httpStatus = response.statusCode;
    result.networkError = static_cast<int>(response.curlResult);
    std::string content;
    result.error = responseContent(response, content);
    if (!result.error.empty())
        return;
    if (!ai_secondary::parseLineResponse(content, request.lines.size(), requested, result.lines)) {
        result.lines.clear();
        result.error = L"AI 返回的行数或格式与歌词不一致";
        return;
    }
    result.ok = true;
}

struct DoneFlag {
    std::shared_ptr<std::atomic<bool>> value;
    ~DoneFlag() { value->store(true); }
};

} // namespace

namespace ai_secondary {

bool eligible(const std::vector<LyricLine>& lines, AiSecondaryKind kind,
              AiTargetLanguage language, AiTranslationStyle style) {
    const LyricScript script = detectScript(lines);
    if (kind == AiSecondaryKind::Romanization)
        return script == LyricScript::Japanese || script == LyricScript::Korean;
    const bool chineseOutput = outputsChinese(language, style);
    switch (script) {
    case LyricScript::None:
        return false;
    case LyricScript::Chinese:
        return !chineseOutput;
    case LyricScript::Latin:
        return chineseOutput;
    default:
        return true;
    }
}

uint64_t contentHash(const std::vector<LyricLine>& lines) {
    uint64_t hash = kFnvOffset;
    for (const auto& line : lines)
        hash = fnv1a(hash, line.text);
    return hash;
}

uint64_t contentHash(const std::vector<std::wstring>& lines) {
    uint64_t hash = kFnvOffset;
    for (const auto& line : lines)
        hash = fnv1a(hash, line);
    return hash;
}

std::string apiBaseUrl(const std::wstring& baseUrl) {
    std::string url = lyric_detail::toUtf8(trimmed(baseUrl));
    while (!url.empty() && url.back() == '/')
        url.pop_back();
    constexpr std::string_view suffix = "/chat/completions";
    if (url.ends_with(suffix))
        url.resize(url.size() - suffix.size());
    return url;
}

std::string chatCompletionsUrl(const std::wstring& baseUrl) {
    return apiBaseUrl(baseUrl) + "/chat/completions";
}

std::string modelsUrl(const std::wstring& baseUrl) {
    return apiBaseUrl(baseUrl) + "/models";
}

bool parseModelList(const std::string& body, std::vector<AiModelInfo>& out) {
    const json value = json::parse(body, nullptr, false);
    if (value.is_discarded())
        return false;
    const json* items = nullptr;
    if (value.is_object() && value.contains("data") && value["data"].is_array())
        items = &value["data"];
    else if (value.is_array())
        items = &value;
    if (!items)
        return false;
    auto stringOf = [](const json& item, const char* key) {
        if (item.is_object() && item.contains(key) && item[key].is_string())
            return trimmed(lyric_detail::toWide(item[key].get<std::string>()));
        return std::wstring();
    };
    std::vector<AiModelInfo> models;
    for (const auto& item : *items) {
        AiModelInfo model;
        if (item.is_string()) {
            model.id = trimmed(lyric_detail::toWide(item.get<std::string>()));
        } else {
            model.id = stringOf(item, "id");
            model.name = stringOf(item, "display_name");
            if (model.name.empty())
                model.name = stringOf(item, "name");
            model.group = stringOf(item, "owned_by");
        }
        if (model.id.empty())
            continue;
        if (const size_t slash = model.id.find(L'/'); slash != std::wstring::npos && slash > 0)
            model.group = model.id.substr(0, slash);
        if (model.name == model.id)
            model.name.clear();
        const bool duplicate = std::any_of(models.begin(), models.end(), [&](const AiModelInfo& m) {
            return m.id == model.id;
        });
        if (!duplicate)
            models.push_back(std::move(model));
    }
    out = std::move(models);
    return true;
}

bool parseLineResponse(const std::string& content, size_t lineCount,
                       const std::vector<size_t>& requested, std::vector<std::wstring>& out) {
    const size_t begin = content.find('{');
    const size_t end = content.rfind('}');
    if (begin == std::string::npos || end == std::string::npos || end < begin)
        return false;
    const json value = json::parse(content.substr(begin, end - begin + 1), nullptr, false);
    if (value.is_discarded() || !value.is_object() || !value.contains("lines") ||
        !value["lines"].is_array())
        return false;
    std::vector<std::wstring> lines(lineCount);
    std::vector<bool> seen(lineCount, false);
    for (const auto& item : value["lines"]) {
        if (!item.is_object() || !item.contains("i") || !item.contains("text") ||
            !item["text"].is_string())
            continue;
        const json& indexValue = item["i"];
        long long index = -1;
        if (indexValue.is_number_integer())
            index = indexValue.get<long long>();
        else if (indexValue.is_string())
            index = std::strtoll(indexValue.get<std::string>().c_str(), nullptr, 10);
        if (index < 0 || static_cast<size_t>(index) >= lineCount)
            continue;
        lines[static_cast<size_t>(index)] =
            trimmed(lyric_detail::toWide(item["text"].get<std::string>()));
        seen[static_cast<size_t>(index)] = true;
    }
    for (const size_t index : requested) {
        if (index >= lineCount || !seen[index])
            return false;
    }
    out = std::move(lines);
    return true;
}

bool loadApiKey(std::wstring& apiKey) {
    std::string blob;
    if (!credential_store::read(kApiKeyTarget, blob)) {
        apiKey.clear();
        return false;
    }
    apiKey = lyric_detail::toWide(blob);
    return !apiKey.empty();
}

bool saveApiKey(const std::wstring& apiKey) {
    const std::wstring value = trimmed(apiKey);
    if (value.empty()) {
        credential_store::remove(kApiKeyTarget);
        return true;
    }
    return credential_store::write(kApiKeyTarget, lyric_detail::toUtf8(value));
}

} // namespace ai_secondary

struct AiSecondaryLyricProvider::Impl {
    struct Worker {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done = std::make_shared<std::atomic<bool>>(false);
    };

    std::atomic<bool> shutdown{false};
    std::mutex mutex;
    std::vector<Worker> workers;

    ~Impl() {
        shutdown.store(true);
        std::lock_guard<std::mutex> lock(mutex);
        for (auto& worker : workers) {
            if (worker.thread.joinable())
                worker.thread.join();
        }
    }

    void push(Worker worker) {
        std::lock_guard<std::mutex> lock(mutex);
        std::erase_if(workers, [](Worker& value) {
            if (!value.done->load())
                return false;
            if (value.thread.joinable())
                value.thread.join();
            return true;
        });
        workers.push_back(std::move(worker));
    }
};

AiSecondaryLyricProvider::AiSecondaryLyricProvider() : impl_(std::make_unique<Impl>()) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

AiSecondaryLyricProvider::~AiSecondaryLyricProvider() = default;

void AiSecondaryLyricProvider::requestAsync(AiSecondaryRequest request, ResultCallback cb) {
    Impl* impl = impl_.get();
    Impl::Worker worker;
    auto done = worker.done;
    worker.thread = std::thread([impl, request = std::move(request), cb = std::move(cb),
                                 done]() mutable {
        DoneFlag doneFlag{done};
        const auto started = std::chrono::steady_clock::now();
        AiSecondaryResult result;
        try {
            std::vector<size_t> requested;
            for (size_t i = 0; i < request.lines.size(); ++i) {
                if (!trimmed(request.lines[i]).empty())
                    requested.push_back(i);
            }
            const std::wstring path = cachePath(request, ai_secondary::contentHash(request.lines));
            if (requested.empty()) {
                result.error = L"没有可处理的歌词";
            } else if (!path.empty() && loadCache(path, request.lines.size(), result.lines)) {
                result.ok = true;
                result.fromCache = true;
            } else if (request.cacheOnly) {
                result.cacheMiss = true;
            } else {
                fetchFromService(request, requested, impl->shutdown, result);
                if (result.ok && !path.empty())
                    saveCache(path, request, result.lines);
            }
        } catch (...) {
            result = {};
            result.error = L"AI 补全失败";
        }
        result.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - started)
                               .count();
        runtime_log::writef(L"[lyric][ai] kind=%ls result=%ls source=%ls lines=%zu "
                            L"elapsed=%lldms http=%ld curl=%d error=\"%ls\"",
                            request.kind == AiSecondaryKind::Translation ? L"translation"
                                                                         : L"romanization",
                            result.ok ? L"success" : L"failed",
                            result.fromCache   ? L"cache"
                            : result.cacheMiss ? L"cache-miss"
                                               : L"service",
                            request.lines.size(),
                            static_cast<long long>(result.elapsedMs), result.httpStatus,
                            result.networkError, result.error.c_str());
        if (!impl->shutdown.load() && cb)
            cb(std::move(result));
    });
    impl_->push(std::move(worker));
}

void AiSecondaryLyricProvider::listModelsAsync(AiServiceConfig service, ModelListCallback cb) {
    Impl* impl = impl_.get();
    Impl::Worker worker;
    auto done = worker.done;
    worker.thread = std::thread([impl, service = std::move(service), cb = std::move(cb),
                                 done]() mutable {
        DoneFlag doneFlag{done};
        AiModelListResult result;
        try {
            const HttpResponse response = performRequest(
                service, ai_secondary::modelsUrl(service.baseUrl), nullptr, impl->shutdown);
            result.error = transportError(response);
            if (result.error.empty()) {
                if (!ai_secondary::parseModelList(response.body, result.models))
                    result.error = L"模型列表格式无法识别";
                else if (result.models.empty())
                    result.error = L"接口没有返回可用模型";
                else
                    result.ok = true;
            }
            runtime_log::writef(L"[lyric][ai] list-models result=%ls count=%zu http=%ld curl=%d",
                                result.ok ? L"success" : L"failed", result.models.size(),
                                response.statusCode, static_cast<int>(response.curlResult));
        } catch (...) {
            result = {};
            result.error = L"获取模型列表失败";
        }
        if (!impl->shutdown.load() && cb)
            cb(std::move(result));
    });
    impl_->push(std::move(worker));
}

void AiSecondaryLyricProvider::testConnectionAsync(AiServiceConfig service,
                                                   ConnectionCallback cb) {
    Impl* impl = impl_.get();
    Impl::Worker worker;
    auto done = worker.done;
    worker.thread = std::thread([impl, service = std::move(service), cb = std::move(cb),
                                 done]() mutable {
        DoneFlag doneFlag{done};
        AiConnectionResult result;
        try {
            json message;
            message["role"] = "user";
            message["content"] = "ping";
            json body;
            body["model"] = lyric_detail::toUtf8(service.model);
            body["messages"] = json::array();
            body["messages"].push_back(std::move(message));
            const HttpResponse response = postChatCompletion(service, body, impl->shutdown);
            std::string content;
            const std::wstring error = responseContent(response, content);
            result.ok = error.empty();
            result.message = result.ok ? L"连接成功" : error;
            runtime_log::writef(L"[lyric][ai] connection-test result=%ls http=%ld curl=%d",
                                result.ok ? L"success" : L"failed", response.statusCode,
                                static_cast<int>(response.curlResult));
        } catch (...) {
            result.message = L"连接测试失败";
        }
        if (!impl->shutdown.load() && cb)
            cb(std::move(result));
    });
    impl_->push(std::move(worker));
}
