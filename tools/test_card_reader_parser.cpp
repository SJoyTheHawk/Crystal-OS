#include "card_frame_parser.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

using Parser = CardFrameParser;
using Event = Parser::Event;

void require(bool condition, const char *message)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

std::vector<Event> feed(Parser &parser, const std::string &bytes, std::uint64_t now_ms)
{
    std::vector<Event> events;
    for (unsigned char byte : bytes) {
        Event event;
        if (parser.push_byte(byte, now_ms, event)) {
            events.push_back(event);
        }
    }
    return events;
}

std::string make_frame(const std::string &card_id)
{
    std::string frame = "c=" + card_id;
    std::uint8_t checksum = 0;
    for (unsigned char byte : frame) {
        checksum ^= byte;
    }
    constexpr char kHex[] = "0123456789abcdef";
    frame.push_back(kHex[(checksum >> 4) & 0x0f]);
    frame.push_back(kHex[checksum & 0x0f]);
    frame.push_back('\n');
    return frame;
}

void test_valid_and_split_frames()
{
    Parser parser;
    const std::string wire = "c=1234567856\n";
    std::vector<Event> events;
    for (char byte : wire) {
        Event event;
        if (parser.push_byte(static_cast<std::uint8_t>(byte), 100, event)) {
            events.push_back(event);
        }
    }

    require(events.size() == 1, "valid frame emits one event");
    require(events[0].type == Parser::EventType::kAccepted, "valid frame is accepted");
    require(events[0].card_id_length == 8, "card ID length is preserved");
    require(std::string(events[0].card_id.data(), events[0].card_id_length) == "12345678",
            "card ID is parsed without checksum");
}

void test_whitespace_chatter_and_hex_case()
{
    Parser parser;
    require(feed(parser, "reader ready\n", 0).empty(), "unrelated chatter is ignored");

    const auto events = feed(parser, " \t", 1);
    require(events.empty(), "incomplete prefix does not emit an event");

    const auto crlf = feed(parser, " \tc=ABC1e \r\n", 2);
    require(crlf.size() == 1 && crlf[0].type == Parser::EventType::kAccepted,
            "trimmed CRLF frame with lower-case hex is accepted");
    require(std::string(crlf[0].card_id.data(), crlf[0].card_id_length) == "ABC",
            "frame prefix whitespace is ignored");
}

void test_rejected_frames()
{
    Parser parser;
    const std::vector<std::string> invalid_frames = {
             "c=1234567857\n", // wrong checksum
             "c=12345678G6\n", // malformed checksum digits
             "c=5e\n",         // empty card ID
             "c= 5e\n",        // whitespace-only card ID
             "c=-142\n",       // source protocol's reader-error sentinel
             std::string("c=\xc3\xa9\n", 5), // non-ASCII frame data
    };
    for (const std::string &wire : invalid_frames) {
        const auto events = feed(parser, wire, 100);
        require(events.size() == 1 && events[0].type == Parser::EventType::kRejected,
                "malformed card frame is rejected");
    }
}

void test_duplicate_window_and_last_accepted_id()
{
    Parser parser;
    auto events = feed(parser, make_frame("12345678"), 0);
    require(events.size() == 1 && events[0].type == Parser::EventType::kAccepted,
            "first card read is accepted");

    events = feed(parser, make_frame("12345678"), 9999);
    require(events.size() == 1 && events[0].type == Parser::EventType::kDuplicateSuppressed,
            "repeat inside ten seconds is suppressed");

    events = feed(parser, make_frame("12345678"), 10000);
    require(events.size() == 1 && events[0].type == Parser::EventType::kAccepted,
            "repeat at the ten-second boundary is accepted");

    events = feed(parser, make_frame("ABC"), 10001);
    require(events.size() == 1 && events[0].type == Parser::EventType::kAccepted,
            "a different card is accepted immediately");

    events = feed(parser, make_frame("12345678"), 10002);
    require(events.size() == 1 && events[0].type == Parser::EventType::kAccepted,
            "A-B-A sequence accepts A again because B was the last accepted card");
}

void test_overflow_recovers_at_next_line()
{
    Parser parser;
    const std::string too_long = "c=" + std::string(Parser::kMaxFrameLength + 10, 'x') + "00\n";
    auto events = feed(parser, too_long, 0);
    require(events.size() == 1 && events[0].type == Parser::EventType::kRejected,
            "oversized candidate frame is rejected");

    events = feed(parser, make_frame("12345678"), 1);
    require(events.size() == 1 && events[0].type == Parser::EventType::kAccepted,
            "parser accepts a valid frame after an oversized line");
}

} // namespace

int main()
{
    test_valid_and_split_frames();
    test_whitespace_chatter_and_hex_case();
    test_rejected_frames();
    test_duplicate_window_and_last_accepted_id();
    test_overflow_recovers_at_next_line();
    std::puts("PASS: card frame parser framing, checksum, validation, duplicate window and recovery");
    return 0;
}
