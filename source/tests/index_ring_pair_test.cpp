#include "index_ring_pair.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <memory>
#include <vector>

static void check(bool ok) { if (!ok) std::abort(); }

struct Eye {
    uint64_t list, offset;
    uint32_t views{}, uploads{};
    std::vector<uint32_t> actual;
    bool DrawIndexedAt(uint64_t current,uint32_t n,uint64_t generation) {
        if (list!=generation) return false;
        check(offset==current && n==3);
        ++views;
        return true;
    }
    void DrawIndexed(const uint32_t* data,uint32_t n) {
        ++uploads;
        actual.assign(data,data+n);
    }
};

int main() {
    auto cache=std::make_unique<IndexRingPair>();
    std::array<uint32_t,3> caller={7,19,42};
    const std::vector<uint32_t> expected(caller.begin(),caller.end());
    auto token=cache->remember(caller.data(),3,128,256,11,29);
    check(token!=UINT64_MAX && cache->valid(token,3,11,29));
    check(!cache->valid(token,2,11,29) && !cache->valid(token,3,12,29) && !cache->valid(UINT64_MAX,3,11,29));
    caller.fill(99);
    // Native PrepareDraw can open a new list on either, both, or neither eye
    // after generation validation. Each eye must issue exactly one draw.
    for (unsigned mask=0;mask<4;++mask) {
        Eye left{11+(mask&1u),128}, right{29+(mask>>1u),256};
        cache->draw(left,right,token);
        for (const Eye* eye:{&left,&right}) {
            check(eye->views+eye->uploads==1);
            if (eye->uploads) check(eye->actual==expected);
        }
        check(left.uploads==(mask&1u) && right.uploads==(mask>>1u));
    }
    check(cache->reused==4 && cache->fallbackEyes==4);
    check(cache->remember(caller.data(),3,UINT64_MAX,123,11,29)==UINT64_MAX);
    check(cache->remember(caller.data(),3,101,UINT64_MAX,11,29)==UINT64_MAX);
    check(cache->remember(nullptr,3,101,123,11,29)==UINT64_MAX);
    auto newer=cache->remember(caller.data(),3,128,256,12,29);
    check(newer!=token && !cache->valid(token,3,12,29));
    check(cache->valid(newer,3,12,29));
    check(cache->remember(caller.data(),UINT32_MAX,0,0,12,29)==UINT64_MAX);
    for (unsigned i=1;i<4096;++i) check(cache->remember(caller.data(),3,0,0,12,29)!=UINT64_MAX);
    check(cache->remember(caller.data(),3,0,0,12,29)==UINT64_MAX);
    check(cache->valid(newer,3,12,29));
    std::vector<uint32_t> full(1024*1024);
    const auto last=cache->remember(full.data(),uint32_t(full.size()),8,12,12,30);
    check(last!=UINT64_MAX && !cache->valid(newer,3,12,30));
    check(cache->remember(caller.data(),3,0,0,12,30)==UINT64_MAX);
}
