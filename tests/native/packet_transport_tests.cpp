#include "goldcraft/packet_entities.hpp"
#include "goldcraft/endpoint.hpp"
#include <cassert>
#include <iostream>
#include <numeric>
#include <vector>

using namespace goldcraft::packet_entities;
namespace {
// Enumerate every encodable reference over the two engine history sizes.
// The reference is the last occurrence of its low byte at or before the ACK.
unsigned history_checks() {
    static_assert(delta_frame(307, 245, 245, 63) == 245);
    static_assert(delta_frame(308, 245, 245, 63) == -1);
    static_assert(delta_frame(308, 306, 245, 63) == -1);
    static_assert(delta_frame(512, 511, 255, 63) == 511);
    static_assert(delta_frame(513, 512, 0, 63) == 512);
    static_assert(delta_frame(513, 256, 0, 63) == -1);
    static_assert(delta_frame(2, 1, 0, 63) == -1);
    static_assert(delta_frame(2, 0, 0, 63) == -1);
    static_assert(delta_frame(7, 8, 6, 63) == -1);
    static_assert(delta_frame(9, 8, 8, 0) == -1);
    static_assert(delta_frame(9, 8, 8, 1) == -1);
    static_assert(delta_frame(0x7fffffff, 0x7ffffffe, 254, 63) == 0x7ffffffe);
    unsigned checks = 0;
    for (int mask : {7, 63}) {
        for (int ack = 1; ack <= 512; ++ack) {
            for (int length : {0, 1, 2, 6, 7, 8, 31, 61, 62, 63, 64, 65, 127, 255, 256, 257, 513}) {
                const int outgoing = ack + length;
                for (int requested = -1; requested <= 256; ++requested) {
                    int want = -1;
                    if (length && requested >= 0 && requested <= 255) {
                        int frame = (ack / 256) * 256 + requested;
                        if (frame > ack) frame -= 256;
                        if (frame > 0 && frame > outgoing - mask) want = frame;
                    }
                    assert(delta_frame(outgoing, ack, requested, mask) == want);
                    ++checks;
                }
            }
        }
    }
    return checks;
}
unsigned slot_checks() {
    static_assert(sizeof(DeltaHistory) == 64 * sizeof(int));
    unsigned checks = 0;
    for (int mask : {7, 63}) {
        DeltaHistory first, other;
        first.store(1, mask, true);
        assert(first.reference(2, 1, 1, mask) == 1);
        assert(other.reference(2, 1, 1, mask) == -1);
        // Same low byte and same slot, but an entirely different full sequence.
        assert(first.reference(258, 257, 1, mask) == -1);
        first.store(257, mask, true);
        assert(first.reference(258, 257, 1, mask) == 1);
        assert(first.reference(2, 1, 1, mask) == -1);
        first.store(257, mask, false);
        assert(first.reference(258, 257, 1, mask) == -1);
        first.store(1, mask, true);
        other.store(1, mask, true);
        first.reset(); // reconnect
        assert(first.reference(2, 1, 1, mask) == -1);
        assert(other.reference(2, 1, 1, mask) == 1);
        other.reset(); // map change
        assert(other.reference(2, 1, 1, mask) == -1);
        // Across four byte wraps, alternate two clients. Every 11th packet
        // lacks a snapshot and every 13th is channel traffic without a frame.
        for (int seq = 1; seq <= 1024; ++seq) {
            if (seq % 13) first.store(seq, mask, seq % 11 != 0);
            other.store(seq, mask, seq % 2 == 0);
            for (int delay : {0, 1, 5, 6, 61, 62, 63, 255, 256}) {
                const int ack = seq - delay;
                for (int byte = 0; byte <= 255; ++byte) {
                    int wantFirst = -1, wantOther = -1;
                    // Derive expected values independently from the recent
                    // packet timeline, never from the implementation's ring.
                    for (int n = ack; n > 0 && n > seq + 1 - mask; --n) {
                        if ((n & 255) != byte) continue;
                        if (n % 13 && n % 11) wantFirst = byte;
                        if (n % 2 == 0) wantOther = byte;
                        break;
                    }
                    assert(first.reference(seq + 1, ack, byte, mask) == wantFirst);
                    assert(other.reference(seq + 1, ack, byte, mask) == wantOther);
                    checks += 2;
                }
            }
        }
    }
    DeltaHistory invalid;
    for (int mask : {-1, 0, 1, 64, 255, 0x7fffffff}) {
        invalid.store(256, mask, true);
        assert(invalid.reference(257, 256, 0, mask) == -1);
    }
    return checks;
}
Reassembler receiver;
std::array<std::uint8_t, max_message> payload;
using Datagram = std::array<std::uint8_t, wire_bytes>;
Datagram packet(std::size_t size, unsigned sequence, unsigned index, std::size_t &written) {
    Datagram out{};
    written = encode(std::span(payload).first(size), sequence, index, out);
    assert(written);
    return out;
}
}
int main() {
    const auto history = history_checks();
    const auto slots = slot_checks();
    {
        goldcraft::transport_detail::ReceiveBuffer<32> queue;
        std::array<std::uint8_t,32> bytes{};
        std::iota(bytes.begin(),bytes.end(),0);
        queue.append(bytes);
        const auto first = queue.pending().data();
        queue.consume(17);
        assert(queue.pending().data() == first + 17 && queue.size() == 15);
        bool rejected = false;
        try { queue.append(bytes); } catch (const goldcraft::ProtocolError&) { rejected = true; }
        assert(rejected && queue.pending().front() == 17);
        queue.append(std::span(bytes).first(17));
        for (unsigned i = 0; i < 32; ++i) assert(queue.pending()[i] == (i + 17) % 32);
        queue.consume(32);
        assert(queue.pending().empty());
        queue.append(bytes);
        queue.consume(7);
        queue.clear();
        queue.append(std::span(bytes).last(1));
        assert(queue.size() == 1 && queue.pending()[0] == 31);
    }
    for (std::size_t i = 0; i < payload.size(); ++i) payload[i] = std::uint8_t(i * 31 + i / 251);
    unsigned cases = 0, sequence = 1;
    for (const auto size : {1u, 1379u, 1380u, 4000u, 6009u, 6010u, 11904u, 32000u, 65536u}) {
        for (const bool reverse : {false, true}) {
            receiver.reset();
            const auto count = unsigned((size + fragment_bytes - 1) / fragment_bytes);
            for (unsigned i = 0; i < count; ++i) {
                std::size_t bytes;
                const auto index = reverse ? count - i - 1 : i;
                auto wire = packet(size, sequence, index, bytes);
                const auto result = receiver.accept({wire.data(), bytes}, 41, 10 + i * .001);
                assert(result == (i + 1 == count ? Result::complete : Result::incomplete));
                if (i + 1 != count)
                    assert(receiver.accept({wire.data(), bytes}, 41, 10 + i * .001) == Result::incomplete);
            }
            assert(receiver.data().size() == size && std::equal(receiver.data().begin(), receiver.data().end(), payload.begin()));
            std::size_t bytes;
            const auto again = packet(size, sequence, 0, bytes);
            assert(receiver.accept({again.data(), bytes}, 41, 10.1) == Result::rejected);
            ++sequence; ++cases;
        }
    }
    receiver.reset();
    std::size_t bytes;
    auto first = packet(65536, 100, 0, bytes);
    assert(receiver.accept({first.data(), bytes}, 41, 10) == Result::incomplete);
    assert(receiver.accept({first.data(), bytes}, 42, 10) == Result::rejected);
    auto conflict = first; conflict[header_bytes] ^= 1;
    assert(receiver.accept({conflict.data(), bytes}, 41, 10.1) == Result::rejected);
    assert(receiver.accept({first.data(), bytes}, 41, 10.2) == Result::rejected);
    first = packet(65536, 101, 0, bytes);
    assert(receiver.accept({first.data(), bytes}, 41, 11) == Result::incomplete);
    auto last = packet(65536, 101, 47, bytes);
    assert(receiver.accept({last.data(), bytes}, 41, 13.1) == Result::rejected);
    first = packet(1, 102, 0, bytes);
    assert(receiver.accept({first.data(), bytes}, 41, 13.2) == Result::complete);
    receiver.reset();
    first = packet(1, sequence_mask, 0, bytes);
    assert(receiver.accept({first.data(), bytes}, 41, 15) == Result::complete);
    first = packet(1, 1, 0, bytes);
    assert(receiver.accept({first.data(), bytes}, 41, 15.1) == Result::complete);
    first = packet(1, sequence_mask, 0, bytes);
    assert(receiver.accept({first.data(), bytes}, 41, 15.2) == Result::rejected);
    ++cases;
    receiver.reset();
    first = packet(32000, 120, 0, bytes);
    for (std::size_t i = 9; i < bytes; ++i) {
        receiver.reset();
        assert(receiver.accept({first.data(), i}, 41, 20) == Result::rejected);
    }
    for (const auto at : {4u, 9u, 13u, 17u, 19u}) {
        auto bad = first;
        write(bad, at, 0xffffffffu, at >= 17 ? 2 : 4);
        receiver.reset();
        assert(receiver.accept({bad.data(), bytes}, 41, 20) == Result::rejected);
    }
    auto native = first; native[8] = 0x21;
    assert(receiver.accept({native.data(), bytes}, 41, 20) == Result::native);
    assert(!encode({}, 1, 0, native));
    assert(!encode(payload, 0, 0, native));
    assert(!encode(payload, 1, max_fragments, native));
    ++cases;
    std::cout << "{\"packetTransport\":true,\"cases\":" << cases
              << ",\"historyChecks\":" << history
              << ",\"slotChecks\":" << slots
              << ",\"maxBytes\":" << max_message << ",\"maxFragments\":" << max_fragments
              << ",\"reorderDuplicateLossExpiryWrapSourceChecks\":true,\"passed\":true}\n";
}
