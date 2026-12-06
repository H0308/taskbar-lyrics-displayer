#pragma once

#include "lyric/ai_secondary_types.h"
#include "lyric/lyric_types.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct AiSecondaryRequest {
    AiServiceConfig service;
    AiSecondaryKind kind = AiSecondaryKind::Translation;
    AiTargetLanguage language = AiTargetLanguage::SimplifiedChinese;
    AiTranslationStyle style = AiTranslationStyle::Standard;
    bool cacheOnly = false; // 只读取本地缓存，未命中时不联网
    std::wstring title;
    std::wstring artist;
    std::vector<std::wstring> lines; // 原文，按歌词行号排列
    std::wstring cacheDir;
};

// lines 与请求行号一一对应；空字符串表示该行无需补全。
struct AiSecondaryResult {
    bool ok = false;
    bool fromCache = false;
    bool cacheMiss = false; // cacheOnly 请求未命中缓存
    std::vector<std::wstring> lines;
    std::wstring error;
    long httpStatus = 0;
    int networkError = 0;
    int64_t elapsedMs = 0;
};

struct AiConnectionResult {
    bool ok = false;
    std::wstring message;
};

struct AiModelListResult {
    bool ok = false;
    std::vector<std::wstring> models; // 已去重并按名称排序
    std::wstring error;
};

namespace ai_secondary {

// 按原文文字类型粗判是否值得请求：中文原文不翻译成中文，罗马音只针对日语和韩语。
bool eligible(const std::vector<LyricLine>& lines, AiSecondaryKind kind,
              AiTargetLanguage language, AiTranslationStyle style);
uint64_t contentHash(const std::vector<LyricLine>& lines);
uint64_t contentHash(const std::vector<std::wstring>& lines);
std::string chatCompletionsUrl(const std::wstring& baseUrl);
std::string modelsUrl(const std::wstring& baseUrl);
// 解析 GET /models 的返回体（OpenAI 格式 data[].id）。
bool parseModelList(const std::string& body, std::vector<std::wstring>& out);
// content 为模型回复正文；requested 中的每个行号都必须出现，否则整首作废。
bool parseLineResponse(const std::string& content, size_t lineCount,
                       const std::vector<size_t>& requested, std::vector<std::wstring>& out);
bool loadApiKey(std::wstring& apiKey);
// 空值表示删除已保存的 API Key。
bool saveApiKey(const std::wstring& apiKey);

} // namespace ai_secondary

// 每个请求独立线程执行；结果在工作线程回调，调用方负责投递回拥有线程。
class AiSecondaryLyricProvider {
public:
    using ResultCallback = std::function<void(AiSecondaryResult)>;
    using ConnectionCallback = std::function<void(AiConnectionResult)>;
    using ModelListCallback = std::function<void(AiModelListResult)>;

    AiSecondaryLyricProvider();
    ~AiSecondaryLyricProvider();

    AiSecondaryLyricProvider(const AiSecondaryLyricProvider&) = delete;
    AiSecondaryLyricProvider& operator=(const AiSecondaryLyricProvider&) = delete;

    void requestAsync(AiSecondaryRequest request, ResultCallback cb);
    void testConnectionAsync(AiServiceConfig service, ConnectionCallback cb);
    void listModelsAsync(AiServiceConfig service, ModelListCallback cb);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
