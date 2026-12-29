/* Copyright 2026 Jaakko Keränen <jaakko.keranen@iki.fi>

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. */

#include "textlang.h"

#include <stdlib.h>

/* Common characters that are only used in one of the languages. Sorted for binary search. */

static const uint16_t japaneseOnly_[] =
    u"両乗仏価働児円剰労効単営団囲図圧塁塩売変姉実対巻帰広廃弐従徳応悩戦戻払抜択拝拠拡"
    u"掲揺検楽様権歩歳毎気沢浄涙済焼猟産畳発県砕竜粛経続総緑縄聴脳薬覇覚覧観訳読謡譲転"
    u"辺込逓遅釈鉄鋳関闘霊頼顔駅験髪黒黙齢";

static const uint16_t simplifiedOnly_[] =
    u"业东两严临为举义乐习书买产亲亿仅们众传伤关兴军农净减凤创别务动劳势华协单卖卫厅历"
    u"压县发变吗吴员响团园围图场块处备够头夺奖妇实审宽对导尔层岁岛币师带帮庆库应开张强"
    u"归录彻忆态总恶悬惯戏战户执扩扫护报拥择损换摇时显晓杀杂权杨标树样桥检欢毕汇汉沟测"
    u"济浓满灵灾热爱环现电疗盘矿础积稳穷竞笔签简类紧红约级纪纯纸线组织终绍经结给绝统继"
    u"续维综绿罢职联脑脸艺节获营虑虽补见规视览觉认讨让训议记讲许论设访证评识词试诗话该"
    u"详语误说请读谁调谈谢负财责败货质费资赛趋跃车轻输边达迁过运还这进远选逻遗邮郑释针"
    u"钟钱银销锁错键镇长门闭问间闻阅队阳阴阶际陆陈险隐难顶项顺须预领频题颜额风飘飞马验"
    u"鱼鲜鸟齐龙";

static const uint16_t traditionalOnly_[] =
    u"亞來們傳價內兩區吳單嗎囉國圖夠妳學實寫將對屬帶廣從悅應戰戶擇據擴數斂斷會條樂樓樣"
    u"檢權歡氣沒濟灣爭獨獻產畫當發盡礦禮稅稱穩竊經總聲聽脫臺與舉舊萬藝處號蟲覺觀觸說證"
    u"譯讀變讓豐貳賣輕轉辦辭這遲邊鄰醫錄鐵關隨險雙雜靈體鬥麥麵麼黃點黨齊齒龜";

static const uint16_t cantoneseOnly_[] =
    u"佢冇冚咁咗哋啱啲喺嗰嘅嘢噉嚟搵攞瞓";

static int cmpU16_(const void *a, const void *b) {
    return iCmp(*(const uint16_t *) a, *(const uint16_t *) b);
}

#define contains_CharTable_(table, ch) \
    (bsearch(&(uint16_t){ ch }, table, iElemCount(table) - 1 /* NULL */, sizeof(uint16_t), \
             cmpU16_) != NULL)

static iBool isKana_Char_(iChar c) {
    return (c >= 0x3041 && c <= 0x3096) || (c >= 0x30a1 && c <= 0x30fa) ||
           (c >= 0xff66 && c <= 0xff9d /* halfwidth */);
}

static iBool isHangul_Char_(iChar c) {
    return (c >= 0xac00 && c <= 0xd7a3) || (c >= 0x1100 && c <= 0x11ff) ||
           (c >= 0x3131 && c <= 0x318e);
}

static iBool isBopomofo_Char_(iChar c) {
    return c >= 0x3105 && c <= 0x312f;
}

static iBool isHan_Char_(iChar c) {
    return (c >= 0x4e00 && c <= 0x9fff) || (c >= 0x3400 && c <= 0x4dbf) ||
           (c >= 0x20000 && c <= 0x3ffff);
}

static iBool nextSubtag_(iRangecc langTag, iRangecc *subtag) {
    subtag->start = subtag->end ? subtag->end + 1 : langTag.start;
    if (subtag->start >= langTag.end) {
        return iFalse;
    }
    for (subtag->end = subtag->start; subtag->end < langTag.end; subtag->end++) {
        if (*subtag->end == '-' || *subtag->end == '_') break;
    }
    return iTrue;
}

static iBool isChinese_TextLang_(enum iTextLang d) {
    return d == simplifiedChinese_TextLang || d == traditionalChinese_TextLang ||
           d == hongKongChinese_TextLang;
}

static iBool isChineseTag_(iRangecc langTag) {
    iRangecc primary = iNullRange;
    return nextSubtag_(langTag, &primary) &&
           (equalCase_Rangecc(primary, "zh") || equalCase_Rangecc(primary, "cmn"));
}

/*----------------------------------------------------------------------------------------------*/

enum iTextLang fromTag_TextLang(iRangecc langTag) {
    iRangecc subtag = iNullRange;
    if (!nextSubtag_(langTag, &subtag)) {
        return undefined_TextLang;
    }
    if (equalCase_Rangecc(subtag, "ja")) {
        return japanese_TextLang;
    }
    if (equalCase_Rangecc(subtag, "ko")) {
        return korean_TextLang;
    }
    enum iTextLang lang = undefined_TextLang;
    if (equalCase_Rangecc(subtag, "yue")) {
        lang = hongKongChinese_TextLang;
    }
    else if (!isChineseTag_(langTag)) {
        return undefined_TextLang;
    }
    while (nextSubtag_(langTag, &subtag)) {
        if (equalCase_Rangecc(subtag, "Hans")) {
            return simplifiedChinese_TextLang;
        }
        if (equalCase_Rangecc(subtag, "HK") || equalCase_Rangecc(subtag, "MO")) {
            return hongKongChinese_TextLang;
        }
        if (!lang && (equalCase_Rangecc(subtag, "Hant") || equalCase_Rangecc(subtag, "TW"))) {
            lang = traditionalChinese_TextLang;
        }
        else if (!lang && (equalCase_Rangecc(subtag, "CN") || equalCase_Rangecc(subtag, "SG") ||
                           equalCase_Rangecc(subtag, "MY"))) {
            lang = simplifiedChinese_TextLang;
        }
    }
    return lang; /* undefined if the Chinese variant is not specified */
}

enum iTextLang guess_TextLang(iRangecc text) {
    size_t numKana        = 0;
    size_t numHangul      = 0;
    size_t numHan         = 0;
    size_t numJapanese    = 0;
    size_t numSimplified  = 0;
    size_t numTraditional = 0;
    size_t numCantonese   = 0;
    for (const char *pos = text.start; pos < text.end; ) {
        if (~*pos & 0x80) {
            pos++;
            continue;
        }
        iChar     ch;
        const int len = decodeBytes_MultibyteChar(pos, text.end, &ch);
        if (len <= 0) {
            pos++;
            continue;
        }
        pos += len;
        if (isKana_Char_(ch)) {
            numKana++;
        }
        else if (isHangul_Char_(ch)) {
            numHangul++;
        }
        else if (isBopomofo_Char_(ch)) {
            numTraditional++;
        }
        else if (isHan_Char_(ch)) {
            numHan++;
            if (ch > 0xffff) {
                continue;
            }
            if (contains_CharTable_(simplifiedOnly_, ch)) {
                numSimplified++;
            }
            else if (contains_CharTable_(traditionalOnly_, ch)) {
                numTraditional++;
            }
            else if (contains_CharTable_(japaneseOnly_, ch)) {
                numJapanese++;
            }
            else if (contains_CharTable_(cantoneseOnly_, ch)) {
                numCantonese++;
            }
        }
    }
    /* Chinese text may contain a few kana, e.g., in names. */
    const size_t total = numKana + numHangul + numHan;
    if (numHangul && numHangul >= numKana && numHangul * 10 >= total) {
        return korean_TextLang;
    }
    if (numKana && numKana * 10 >= total) {
        return japanese_TextLang;
    }
    numTraditional += numCantonese;
    if (numSimplified > iMax(numTraditional, numJapanese)) {
        return simplifiedChinese_TextLang;
    }
    if (numTraditional > iMax(numSimplified, numJapanese)) {
        return numCantonese * 50 >= numHan && numCantonese ? hongKongChinese_TextLang
                                                           : traditionalChinese_TextLang;
    }
    if (numJapanese > iMax(numSimplified, numTraditional)) {
        return japanese_TextLang;
    }
    return undefined_TextLang;
}

enum iTextLang detect_TextLang(iRangecc langTag, iRangecc text) {
    const enum iTextLang declared = fromTag_TextLang(langTag);
    if (declared) {
        return declared;
    }
    const enum iTextLang guessed = guess_TextLang(text);
    if (isChineseTag_(langTag) && !isChinese_TextLang_(guessed)) {
        return simplifiedChinese_TextLang;
    }
    return guessed;
}

const char *tag_TextLang(enum iTextLang d) {
    static const char *tags[max_TextLang] = {
        NULL, "ja", "ko", "zh-Hans", "zh-Hant", "zh-HK"
    };
    return tags[d];
}
