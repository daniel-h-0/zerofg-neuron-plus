// No bench or FastRPC headers. Compile with the portable kit's public API.
#include "consumer.hpp"
#include <type_traits>

namespace zerofg_hexagon {
static_assert(!std::is_copy_constructible_v<Generator>);
static_assert(!std::is_move_constructible_v<Generator>);
static_assert(std::is_nothrow_destructible_v<Generator>);
void check_callback_types(Generator& g) {
    [[maybe_unused]] Presenter::GenerationCallback make=g.generation();
    [[maybe_unused]] Presenter::GenerationPollCallback done=g.polling();
    [[maybe_unused]] Presenter::SyntheticReleaseCallback drop=g.releasing();
    [[maybe_unused]] Presenter::GenerationShutdownCallback stop=g.stopping();
}
}
