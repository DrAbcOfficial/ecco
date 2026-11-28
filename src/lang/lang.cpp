#include <format>
#include <filesystem>
#include <unordered_map>
#include <algorithm>
#include <tomlplusplus/toml.hpp>

#include "storage/Storage.h"

#include "config/CConfig.h"

#include "lang.h"

#include <meta_api.h>
using namespace EccoMetaUtility;

using lang_pair_t = struct lang_pair_s
{
    std::string key;
    std::string translation;
};

static std::unordered_map<std::string, std::vector<lang_pair_t*>> s_mapTranslations;
static std::unordered_map<std::string, std::vector<lang_pair_t*>> s_mapUserTranslations;
static std::vector<std::string>                                   s_vecAvailableLangs;
static bool                                                       s_bAvailableLangsDirty = true;


std::vector<std::string>& GetAvaliableLangs()
{
    if (s_bAvailableLangsDirty)
    {
        s_vecAvailableLangs.clear();
        s_vecAvailableLangs.reserve(s_mapTranslations.size() + s_mapUserTranslations.size());
        for (const auto& pair : s_mapTranslations)
        {
            s_vecAvailableLangs.push_back(pair.first);
        }
        for (const auto& pair : s_mapUserTranslations)
        {
            s_vecAvailableLangs.push_back(pair.first);
        }
        //合并重复项
        std::sort(s_vecAvailableLangs.begin(), s_vecAvailableLangs.end());
        s_vecAvailableLangs.erase(std::unique(s_vecAvailableLangs.begin(), s_vecAvailableLangs.end()), s_vecAvailableLangs.end());
        s_bAvailableLangsDirty = false;
    }
    return s_vecAvailableLangs;
}


std::string GetTranslation(edict_t* player, std::string key)
{
    //玩家尚未建立存储（未进服/断线竞态）时退回默认语言，而不是解引用空指针
    auto        storage     = GetPlayerStorageItem(player);
    const char* raw_lang    = storage ? storage->GetLang() : nullptr;
    std::string player_lang = (raw_lang && raw_lang[0] != '\0') ? std::string(raw_lang) : GetEccoConfig()->DefaultLang;
    auto        user_it     = s_mapUserTranslations.find(player_lang);
    if (user_it == s_mapUserTranslations.end())
        user_it = s_mapUserTranslations.find(GetEccoConfig()->DefaultLang);
    if (user_it == s_mapUserTranslations.end())
        user_it = s_mapUserTranslations.begin();

    auto it = s_mapTranslations.find(player_lang);
    if (it == s_mapTranslations.end())
        it = s_mapTranslations.find(GetEccoConfig()->DefaultLang);
    if (it == s_mapTranslations.end())
        it = s_mapTranslations.begin();

    std::unordered_map<std::string, lang_pair_t*> pair_map;
    if (it != s_mapTranslations.end())
    {
        for (lang_pair_t* pair : it->second)
        {
            if (pair)
                pair_map[pair->key] = pair;
        }
    }
    if (user_it != s_mapUserTranslations.end())
    {
        for (lang_pair_t* pair : user_it->second)
        {
            if (pair)
                pair_map[pair->key] = pair;
        }
    }
    auto target = pair_map.find(key);
    if (target != pair_map.end())
        return target->second->translation;
    return key;
}

void ResetTranslations()
{
    for (auto& trans : s_mapTranslations)
    {
        for (auto& p : trans.second)
        {
            delete p;
        }
    }
    s_mapTranslations.clear();
    for (auto& trans : s_mapUserTranslations)
    {
        for (auto& p : trans.second)
        {
            delete p;
        }
    }
    s_mapUserTranslations.clear();
    s_vecAvailableLangs.clear();
    s_bAvailableLangsDirty = true;
}
void LoadTranslations()
{
    s_bAvailableLangsDirty = true;
    std::filesystem::path p(GetGameDir());
    p.append("addons/ecco/lang");
    if (!std::filesystem::exists(p))
    {
        LOG_ERROR(PLID, "Ecco language directory does not exist: %s", p.string().c_str());
        return;
    }

    for (const auto& entry : std::filesystem::directory_iterator(p))
    {
        if (entry.is_regular_file() && entry.path().extension() == ".toml")
        {
            try
            {
                std::string lang_name = entry.path().stem().string();
                auto        config    = toml::parse_file(entry.path().string());
                if (lang_name == "user_setting")
                {
                    for (auto tb = config.begin(); tb != config.end(); tb++)
                    {
                        std::string key(tb->first);
                        auto        terverse = config[key].as_table();
                        //顶层出现非表值时 as_table 返回空，跳过而不是解引用
                        if (!terverse)
                            continue;
                        for (auto iter = terverse->begin(); iter != terverse->end(); iter++)
                        {
                            lang_pair_t* lang_pair = new lang_pair_t();
                            lang_pair->key         = iter->first;
                            lang_pair->translation = iter->second.value_or("");
                            s_mapUserTranslations[key].push_back(lang_pair);
                        }
                    }
                }
                else
                {
                    auto terverse = config["Lang"].as_table();
                    if (!terverse)
                    {
                        LOG_ERROR(PLID, "Lang file %s.toml has no [Lang] table, skipped", lang_name.c_str());
                        continue;
                    }
                    for (auto iter = terverse->begin(); iter != terverse->end(); iter++)
                    {
                        lang_pair_t* lang_pair = new lang_pair_t();
                        lang_pair->key         = iter->first;
                        lang_pair->translation = iter->second.value_or("");
                        s_mapTranslations[lang_name].push_back(lang_pair);
                    }
                }
            }
            catch (const toml::parse_error& err)
            {
                auto& src = err.source();
                LOG_ERROR(PLID, "Pharse file %s \n\tat line %d, column %d\n\twith error: %s", src.path.get()->c_str(), src.begin.line, src.begin.column, err.what());
            }
        }
    }
}

std::u8string StringToU8String(std::string str)
{
    return std::u8string(str.begin(), str.end());
}

std::string U8StringToString(std::u8string str)
{
    return std::string(str.begin(), str.end());
}

std::u8string LangReplacePlaceholders(std::u8string text, const std::vector<std::u8string>& args)
{
    for (size_t i = 0; i < args.size() && i <= 5; ++i)
    {
        std::string   tempholder = std::format("{{{}}}", i);
        std::u8string placeholder(tempholder.begin(), tempholder.end());
        size_t        pos = 0;
        while ((pos = text.find(placeholder, pos)) != std::string::npos)
        {
            text.replace(pos, placeholder.length(), args[i]);
            pos += args[i].length();
        }
    }
    return text;
}

void ClientPrintfTranslation(edict_t* target, ClientPrintTarget hud, std::string text_key)
{
    ClientPrintf(target, hud, GetTranslation(target, text_key).c_str());
}