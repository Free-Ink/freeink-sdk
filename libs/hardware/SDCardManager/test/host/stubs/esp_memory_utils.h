#pragma once

namespace fakeSdmmc {
inline bool dmaCapable = true;
}  // namespace fakeSdmmc

inline bool esp_ptr_dma_capable(const void* p) { return p != nullptr && fakeSdmmc::dmaCapable; }
