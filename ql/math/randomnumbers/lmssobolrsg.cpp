/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Abdelmalik Berrada

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

#include <ql/errors.hpp>
#include <ql/math/randomnumbers/lmssobolrsg.hpp>
#include <ql/math/randomnumbers/sobolrsg.hpp>
#include <boost/multiprecision/cpp_int.hpp>
#include <array>

namespace QuantLib {

    // Single-word entropy, four-word pool, no spawn key. This is the fixed
    // entropy mixing scheme of M. E. O'Neill (seed_seq_fe), with the word
    // order of NumPy's SeedSequence.generate_state. Arithmetic wraps at 32 bits.
    std::vector<std::uint32_t> LmsSobolRsg::scrambleSeeds(std::uint32_t seed, Size count) {
        std::uint32_t key = 0x43b0d7e5U;
        const auto hash = [&](std::uint32_t word) {
            word ^= key;
            key *= 0x931e8875U;
            word *= key;
            return word ^ (word >> 16);
        };
        std::array<std::uint32_t, 4> pool = {hash(seed), hash(0), hash(0), hash(0)};
        for (Size i = 0; i < pool.size(); ++i) {
            for (Size j = 0; j < pool.size(); ++j) {
                if (i != j) {
                    const std::uint32_t mix = 0xca01f9ddU * pool[j] - 0x4973f715U * hash(pool[i]);
                    pool[j] = mix ^ (mix >> 16);
                }
            }
        }
        key = 0x8b51f9ddU;
        std::vector<std::uint32_t> result(count);
        for (Size i = 0; i < count; ++i) {
            std::uint32_t word = pool[i % pool.size()] ^ key;
            key *= 0x58f38dedU;
            word *= key;
            result[i] = word ^ (word >> 16);
        }
        return result;
    }

    namespace {

        // PCG XSL RR 128/64 generates only the randomization bits. Each
        // successive 32-bit half supplies its high bit, low half first.
        class ScrambleBits {
            using UInt128 = boost::multiprecision::uint128_t;

          public:
            explicit ScrambleBits(std::uint32_t seed) {
                const auto words = LmsSobolRsg::scrambleSeeds(seed, 8);
                const auto join = [&](Size i) -> UInt128 {
                    return (UInt128(words[i + 1]) << 96) | (UInt128(words[i]) << 64) |
                           (UInt128(words[i + 3]) << 32) | words[i + 2];
                };
                increment_ = (join(4) << 1) | 1;
                state_ = join(0) + increment_;
                advance();
            }

            std::uint32_t next() {
                if (upper_) {
                    upper_ = false;
                    return static_cast<std::uint32_t>(value_ >> 63);
                }
                advance();
                const auto x = static_cast<std::uint64_t>((state_ >> 64) ^ state_);
                const auto rot = static_cast<unsigned int>(state_ >> 122);
                value_ = (x >> rot) | (x << ((64 - rot) & 63));
                upper_ = true;
                return static_cast<std::uint32_t>(value_ >> 31) & 1U;
            }

          private:
            void advance() {
                static const UInt128 multiplier =
                    (UInt128(0x2360ed051fc65da4ULL) << 64) | 0x4385df649fccf645ULL;
                state_ = state_ * multiplier + increment_;
            }

            UInt128 state_, increment_;
            std::uint64_t value_ = 0;
            bool upper_ = false;
        };

    }

    LmsSobolRsg::LmsSobolRsg(Size dimensionality, std::uint32_t seed)
    : point_(dimensionality, 0), sequence_(std::vector<Real>(dimensionality), 1.0) {
        // With Gray coding off, evaluating the basis vectors gives the
        // direction columns directly. Retain their most significant bits.
        SobolRsg base(dimensionality, 42, SobolRsg::JoeKuoD6, false);
        directions_.reserve(bits);
        for (unsigned int j = 0; j < bits; ++j)
            directions_.push_back(base.skipTo((1U << j) - 1));

        ScrambleBits random(seed);
        for (auto& shift : point_)
            for (unsigned int j = 0; j < bits; ++j)
                shift |= random.next() << j;

        for (Size d = 0; d < dimensionality; ++d) {
            // Draw the whole matrix in row-major order, including the
            // discarded upper triangle. The diagonal is always one.
            std::array<std::uint32_t, bits> columns{};
            for (unsigned int row = 0; row < bits; ++row) {
                const auto mask = 1U << (bits - 1 - row);
                columns[row] = mask;
                for (unsigned int col = 0; col < bits; ++col) {
                    if (random.next() && col < row)
                        columns[col] |= mask;
                }
            }
            for (auto& direction : directions_) {
                std::uint32_t scrambled = 0;
                for (unsigned int j = 0; j < bits; ++j) {
                    if ((direction[d] >> (31 - j)) & 1U)
                        scrambled ^= columns[j];
                }
                direction[d] = scrambled;
            }
        }
    }

    const LmsSobolRsg::sample_type& LmsSobolRsg::nextSequence() const {
        QL_REQUIRE(index_ < (1U << bits), "LMS Sobol sequence exhausted");
        if (index_ != 0) {
            // Only the bit at the trailing-zero count changes in Gray code.
            Size column = 0;
            for (auto n = index_; (n & 1U) == 0; n >>= 1)
                ++column;
            for (Size i = 0; i < dimension(); ++i)
                point_[i] ^= directions_[column][i];
        }
        ++index_;
        for (Size i = 0; i < dimension(); ++i)
            sequence_.value[i] = static_cast<Real>(point_[i]) / (1U << bits);
        return sequence_;
    }

}
