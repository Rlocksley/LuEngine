#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

namespace Lu {
    namespace Core {

        // Lightweight Skyline Bottom-Left 2D rectangle packer modeled on WickedEngine's
        // wi::rectpacker::State. Alternately doubles atlas width/height up to maxDim
        // until all rects fit or returns false (allowing the caller to halve resolution).
        class ShadowRectPacker {
        public:
            struct Rect {
                uint32_t id{0};
                int x{0};
                int y{0};
                int w{0};
                int h{0};
                bool packed{false};
            };

            int width{0};
            int height{0};
            std::vector<Rect> rects;

            void clear() {
                width = 0;
                height = 0;
                rects.clear();
            }

            void addRect(uint32_t id, int w, int h) {
                if (w <= 0 || h <= 0) return;
                Rect r{};
                r.id = id;
                r.w = w;
                r.h = h;
                rects.push_back(r);
            }

            // Attempts to pack all added rects into a bin of at most maxDim x maxDim.
            // Starts from at least minStartDim (power of 2) and alternately doubles
            // width and height until everything fits or maxDim is exceeded.
            bool pack(int maxDim, int minStartDim = 256) {
                if (rects.empty()) {
                    width = 0;
                    height = 0;
                    return true;
                }

                int minReqW = minStartDim;
                int minReqH = minStartDim;
                for (const auto& r : rects) {
                    if (r.w > maxDim || r.h > maxDim) {
                        return false;
                    }
                    if (r.w > minReqW) minReqW = r.w;
                    if (r.h > minReqH) minReqH = r.h;
                }

                auto nextPow2 = [](int v) {
                    int p = 1;
                    while (p < v) p <<= 1;
                    return p;
                };

                int curW = std::min(maxDim, nextPow2(minReqW));
                int curH = std::min(maxDim, nextPow2(minReqH));

                // Sort indices by decreasing height, then decreasing width (best skyline packing).
                std::vector<size_t> order(rects.size());
                for (size_t i = 0; i < rects.size(); ++i) order[i] = i;
                std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
                    if (rects[a].h != rects[b].h) return rects[a].h > rects[b].h;
                    return rects[a].w > rects[b].w;
                });

                while (true) {
                    if (tryPackBin(curW, curH, order)) {
                        width = curW;
                        height = curH;
                        return true;
                    }
                    if (curW >= maxDim && curH >= maxDim) {
                        return false;
                    }
                    if (curW <= curH && curW < maxDim) {
                        curW = std::min(maxDim, curW * 2);
                    } else if (curH < maxDim) {
                        curH = std::min(maxDim, curH * 2);
                    } else {
                        curW = std::min(maxDim, curW * 2);
                    }
                }
            }

        private:
            struct SkylineNode {
                int x;
                int y;
                int width;
            };

            bool tryPackBin(int binW, int binH, const std::vector<size_t>& order) {
                std::vector<SkylineNode> skyline;
                skyline.reserve(rects.size() + 4);
                skyline.push_back(SkylineNode{0, 0, binW});

                for (size_t idx : order) {
                    Rect& r = rects[idx];
                    r.packed = false;

                    int bestY = std::numeric_limits<int>::max();
                    int bestX = std::numeric_limits<int>::max();
                    int bestIndex = -1;

                    for (size_t i = 0; i < skyline.size(); ++i) {
                        int y = 0;
                        if (!fitsAt(skyline, i, r.w, r.h, binW, binH, y)) {
                            continue;
                        }
                        if (y < bestY || (y == bestY && skyline[i].x < bestX)) {
                            bestY = y;
                            bestX = skyline[i].x;
                            bestIndex = static_cast<int>(i);
                        }
                    }

                    if (bestIndex < 0) {
                        return false;
                    }

                    r.x = bestX;
                    r.y = bestY;
                    r.packed = true;
                    addSkylineLevel(skyline, static_cast<size_t>(bestIndex), r.x, r.y, r.w, r.h);
                }
                return true;
            }

            static bool fitsAt(const std::vector<SkylineNode>& skyline,
                               size_t startIdx, int w, int h, int binW, int binH, int& outY) {
                const int x = skyline[startIdx].x;
                if (x + w > binW) return false;

                int widthLeft = w;
                size_t i = startIdx;
                int y = skyline[startIdx].y;
                while (widthLeft > 0) {
                    if (i >= skyline.size()) return false;
                    if (skyline[i].y > y) y = skyline[i].y;
                    if (y + h > binH) return false;
                    widthLeft -= skyline[i].width;
                    ++i;
                }
                outY = y;
                return true;
            }

            static void addSkylineLevel(std::vector<SkylineNode>& skyline,
                                        size_t idx, int x, int y, int w, int h) {
                SkylineNode newNode{x, y + h, w};
                skyline.insert(skyline.begin() + static_cast<ptrdiff_t>(idx), newNode);

                for (size_t i = idx + 1; i < skyline.size(); ++i) {
                    const int prevRight = skyline[i - 1].x + skyline[i - 1].width;
                    if (skyline[i].x < prevRight) {
                        const int shrink = prevRight - skyline[i].x;
                        skyline[i].x += shrink;
                        skyline[i].width -= shrink;
                        if (skyline[i].width <= 0) {
                            skyline.erase(skyline.begin() + static_cast<ptrdiff_t>(i));
                            --i;
                        } else {
                            break;
                        }
                    } else {
                        break;
                    }
                }

                // Merge adjacent skyline segments with identical height.
                for (size_t i = 0; i + 1 < skyline.size(); ++i) {
                    if (skyline[i].y == skyline[i + 1].y) {
                        skyline[i].width += skyline[i + 1].width;
                        skyline.erase(skyline.begin() + static_cast<ptrdiff_t>(i + 1));
                        --i;
                    }
                }
            }
        };

    } // namespace Core
} // namespace Lu
