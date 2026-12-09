/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

class CardFrameParser {
public:
    static constexpr std::size_t kMaxFrameLength = 128;
    static constexpr std::size_t kMaxCardIdLength = kMaxFrameLength - 4;
    static constexpr std::uint64_t kDuplicateWindowMs = 10000;

    enum class EventType : std::uint8_t {
        kAccepted,
        kRejected,
        kDuplicateSuppressed,
    };

    struct Event {
        EventType type = EventType::kRejected;
        std::array<char, kMaxCardIdLength + 1> card_id{};
        std::size_t card_id_length = 0;
    };

    // Feed bytes from any transport. Callers must provide a monotonic timestamp
    // in milliseconds. An event is emitted only for a completed c= frame.
    bool push_byte(std::uint8_t byte, std::uint64_t monotonic_ms, Event &event);

    // Clears both an incomplete frame and duplicate history.
    void reset();

private:
    enum class PrefixState : std::uint8_t {
        kLeadingWhitespace,
        kSawC,
        kCandidate,
        kIgnoreLine,
    };

    bool finish_frame(std::uint64_t monotonic_ms, Event &event);
    void reset_line();

    std::array<char, kMaxFrameLength> frame_{};
    std::size_t frame_length_ = 0;
    PrefixState prefix_state_ = PrefixState::kLeadingWhitespace;
    bool overflow_ = false;

    std::array<char, kMaxCardIdLength + 1> last_card_id_{};
    std::size_t last_card_id_length_ = 0;
    std::uint64_t last_accepted_ms_ = 0;
    bool have_last_card_ = false;
};
