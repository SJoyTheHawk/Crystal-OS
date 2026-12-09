/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "card_frame_parser.hpp"

#include <algorithm>
#include <cstring>

namespace {

bool is_ascii_whitespace(std::uint8_t byte)
{
    return byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n' ||
           byte == '\v' || byte == '\f';
}

int hex_value(char value)
{
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    return -1;
}

} // namespace

bool CardFrameParser::push_byte(std::uint8_t byte, std::uint64_t monotonic_ms, Event &event)
{
    if (byte == '\n') {
        const bool emitted = prefix_state_ == PrefixState::kCandidate && finish_frame(monotonic_ms, event);
        reset_line();
        return emitted;
    }

    switch (prefix_state_) {
    case PrefixState::kLeadingWhitespace:
        if (is_ascii_whitespace(byte)) {
            return false;
        }
        if (byte == 'c') {
            prefix_state_ = PrefixState::kSawC;
        } else {
            prefix_state_ = PrefixState::kIgnoreLine;
        }
        return false;

    case PrefixState::kSawC:
        if (byte == '=') {
            prefix_state_ = PrefixState::kCandidate;
            frame_[0] = 'c';
            frame_[1] = '=';
            frame_length_ = 2;
        } else {
            prefix_state_ = PrefixState::kIgnoreLine;
        }
        return false;

    case PrefixState::kCandidate:
        if (frame_length_ < frame_.size()) {
            frame_[frame_length_++] = static_cast<char>(byte);
        } else {
            overflow_ = true;
        }
        return false;

    case PrefixState::kIgnoreLine:
        return false;
    }

    return false;
}

bool CardFrameParser::finish_frame(std::uint64_t monotonic_ms, Event &event)
{
    event = Event{};
    event.type = EventType::kRejected;

    if (overflow_) {
        return true;
    }

    std::size_t length = frame_length_;
    while (length > 0 && is_ascii_whitespace(static_cast<std::uint8_t>(frame_[length - 1]))) {
        --length;
    }

    // A frame contains "c=", at least one card ID byte and two checksum digits.
    if (length < 5 || length > kMaxFrameLength) {
        return true;
    }

    const std::size_t card_id_length = length - 4;
    if (card_id_length == 0 || card_id_length > kMaxCardIdLength) {
        return true;
    }

    for (std::size_t i = 0; i < length; ++i) {
        if (static_cast<unsigned char>(frame_[i]) > 0x7f) {
            return true;
        }
    }

    const std::size_t checksum_offset = length - 2;
    const int high = hex_value(frame_[checksum_offset]);
    const int low = hex_value(frame_[checksum_offset + 1]);
    if (high < 0 || low < 0) {
        return true;
    }

    std::uint8_t checksum = 0;
    for (std::size_t i = 0; i < checksum_offset; ++i) {
        checksum ^= static_cast<std::uint8_t>(frame_[i]);
    }
    if (checksum != static_cast<std::uint8_t>((high << 4) | low)) {
        return true;
    }

    const char *card_id = frame_.data() + 2;
    if ((card_id_length == 2 && card_id[0] == '-' && card_id[1] == '1') ||
        std::all_of(card_id, card_id + card_id_length, is_ascii_whitespace)) {
        return true;
    }

    if (have_last_card_ &&
        (monotonic_ms < last_accepted_ms_ ||
         monotonic_ms - last_accepted_ms_ >= kDuplicateWindowMs)) {
        last_card_id_.fill('\0');
        last_card_id_length_ = 0;
        have_last_card_ = false;
    }

    const bool same_as_last = have_last_card_ &&
                              last_card_id_length_ == card_id_length &&
                              std::memcmp(last_card_id_.data(), card_id, card_id_length) == 0;
    const bool within_duplicate_window = monotonic_ms >= last_accepted_ms_ &&
                                         monotonic_ms - last_accepted_ms_ < kDuplicateWindowMs;
    if (same_as_last && within_duplicate_window) {
        event.type = EventType::kDuplicateSuppressed;
        return true;
    }

    event.type = EventType::kAccepted;
    event.card_id_length = card_id_length;
    std::copy_n(card_id, card_id_length, event.card_id.begin());
    event.card_id[card_id_length] = '\0';

    std::copy_n(card_id, card_id_length, last_card_id_.begin());
    last_card_id_[card_id_length] = '\0';
    last_card_id_length_ = card_id_length;
    last_accepted_ms_ = monotonic_ms;
    have_last_card_ = true;
    return true;
}

void CardFrameParser::reset_line()
{
    frame_.fill('\0');
    frame_length_ = 0;
    prefix_state_ = PrefixState::kLeadingWhitespace;
    overflow_ = false;
}

void CardFrameParser::reset()
{
    reset_line();
    last_card_id_.fill('\0');
    last_card_id_length_ = 0;
    last_accepted_ms_ = 0;
    have_last_card_ = false;
}
