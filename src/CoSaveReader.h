#pragma once

#include <cstdint>
#include <type_traits>

namespace vehicles {

// F4SE reports a short read as an error, even when probing the end of a valid record.
template <class Serial>
struct CoSaveReader {
    Serial& serial;
    std::uint32_t remaining;

    bool Bytes(void* dst, std::uint32_t size)
    {
        if (size > remaining || (size && serial.ReadRecordData(dst, size) != size)) return false;
        remaining -= size;
        return true;
    }

    template <class... T>
    bool Read(T&... fields)
    {
        static_assert((std::is_trivially_copyable_v<T> && ...));
        return (Bytes(&fields, sizeof(T)) && ...);
    }
};

}
