#pragma once
#include <atomic>

enum class Language : unsigned { TraditionalChinese, English };
inline constexpr const wchar_t* languageNames[]={L"中文",L"English"};
inline std::atomic<Language> currentLanguage=Language::TraditionalChinese;
inline const wchar_t* tr(const wchar_t* zh,const wchar_t* en){
 return currentLanguage.load()==Language::English?en:zh;
}
