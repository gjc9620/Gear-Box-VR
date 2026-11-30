#pragma once

#include <array>
#include <cstdint>
#include <cstring>

// The frontend keeps opaque offsets only until its list generation or guest release
// epoch changes. Each native eye has its own ring offset and can roll to a new
// list independently while PrepareDraw allocates tables. The owned words allow
// just that eye to retry without drawing the other eye twice.
class IndexRingPair {
    struct Range {
        uint64_t leftOffset, rightOffset;
        uint32_t firstWord, wordCount;
    };
    static constexpr uint32_t maxRanges = 4096, maxWords = 1024 * 1024;
    std::array<Range,maxRanges> ranges_;
    std::array<uint32_t,maxWords> words_;
    uint32_t rangeCount_{}, wordCount_{};
    uint64_t firstToken_{}, leftList_{}, rightList_{};
public:
    uint64_t kept{}, reused{}, fallbackEyes{}, copiedWords{}, full{};
    uint64_t remember(const uint32_t* data,uint32_t count,uint64_t leftOffset,uint64_t rightOffset,
                      uint64_t leftList,uint64_t rightList) {
        if (!data || !count || leftOffset==UINT64_MAX || rightOffset==UINT64_MAX) return UINT64_MAX;
        if (leftList!=leftList_ || rightList!=rightList_) {
            firstToken_+=rangeCount_;
            rangeCount_=wordCount_=0;
            leftList_=leftList;
            rightList_=rightList;
        }
        if (rangeCount_==maxRanges || count>maxWords-wordCount_ || firstToken_>=UINT64_MAX-rangeCount_) {
            ++full;
            return UINT64_MAX;
        }
        std::memcpy(words_.data()+wordCount_,data,size_t(count)*sizeof(uint32_t));
        ranges_[rangeCount_]={leftOffset,rightOffset,wordCount_,count};
        wordCount_+=count;
        copiedWords+=count;
        ++kept;
        return firstToken_+rangeCount_++;
    }
    bool valid(uint64_t token,uint32_t count,uint64_t leftList,uint64_t rightList) const {
        return leftList==leftList_ && rightList==rightList_ && token>=firstToken_ &&
               token-firstToken_<rangeCount_ && ranges_[token-firstToken_].wordCount==count;
    }
    const uint32_t* data(uint64_t validToken) const {
        return words_.data()+ranges_[validToken-firstToken_].firstWord;
    }
    template<class Eye>
    void draw(Eye& left,Eye& right,uint64_t token) {
        const auto& range=ranges_[token-firstToken_];
        const auto* data=words_.data()+range.firstWord;
        if (!left.DrawIndexedAt(range.leftOffset,range.wordCount,leftList_)) {
            left.DrawIndexed(data,range.wordCount);
            ++fallbackEyes;
        }
        if (!right.DrawIndexedAt(range.rightOffset,range.wordCount,rightList_)) {
            right.DrawIndexed(data,range.wordCount);
            ++fallbackEyes;
        }
        ++reused;
    }
};
