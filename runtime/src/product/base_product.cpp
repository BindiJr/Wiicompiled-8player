#include "runtime_product.h"

namespace RuntimeProduct {

const Descriptor& Active() noexcept {
    static constexpr Descriptor descriptor{
        Kind::BaseGame,
        "WiiCompiled 8P",
    };
    return descriptor;
}

} // namespace RuntimeProduct
