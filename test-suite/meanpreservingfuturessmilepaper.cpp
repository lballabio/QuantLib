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

#include "toplevelfixture.hpp"
#include <ql/experimental/volatility/meanpreservingfuturessmilesection.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/quotes/simplequote.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace QuantLib;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)
BOOST_AUTO_TEST_SUITE(MeanPreservingFuturesSmileTests)

namespace paperRegression {
    using Smile = MeanPreservingFuturesSmileSection;
    constexpr Size models = 7, sides = 3, smileIndex = 4, draws = 5000;
    using Errors = std::array<std::array<Real, models>, sides>;
    using Counts = std::array<Size, 5>;
    using Sample = std::array<std::array<std::vector<Real>, models>, sides>;

    template <class T>
    T field(std::istream& in) {
        T value{};
        QL_REQUIRE(in >> value, "missing field in HKEX futures smile fixture");
        return value;
    }

    Smile::BaseFit base(std::istream& in) {
        return {field<Real>(in), field<Real>(in), field<Real>(in), field<Real>(in),
                field<Real>(in)};
    }

    Option::Type right(std::istream& in) {
        const char side = field<char>(in);
        QL_REQUIRE(side == 'C' || side == 'P', "unexpected option type");
        return side == 'C' ? Option::Call : Option::Put;
    }

    Handle<Quote> quote(Real value) {
        return Handle<Quote>(ext::make_shared<SimpleQuote>(value));
    }

    Real reduction(const Errors& sse, Size side, Size model) {
        return 100.0 * (1.0 - std::sqrt(sse[side][smileIndex] / sse[side][model]));
    }

    Real quantile(const std::vector<Real>& sorted, Real probability) {
        const Real index = (sorted.size() - 1) * probability;
        const auto lower = static_cast<Size>(index);
        return sorted[lower] + (index - lower) * (sorted[lower + 1] - sorted[lower]);
    }

    void compare(Real value, Real printed) {
        BOOST_CHECK(std::isfinite(value));
        BOOST_CHECK_EQUAL(std::llround(100 * value), std::llround(100 * printed));
    }

    boost::test_tools::assertion_result havePaperData(boost::unit_test::test_unit_id) {
        const auto* name = std::getenv("QL_FUTURES_SMILE_PAPER_DATA");
        boost::test_tools::assertion_result result(name != nullptr && name[0] != '\0');
        if (!result)
            result.message() << "set QL_FUTURES_SMILE_PAPER_DATA to the generated HKEX fixture";
        return result;
    }
}

// Berrada, "A mean-preserving smile for pricing Hang Seng futures options beyond Black 76",
// Tables 1–3, https://zenodo.org/records/24766981 . Raw HKEX observations stay local.
BOOST_AUTO_TEST_CASE(testPublishedFuturesSmileTables,
                     *boost::unit_test::precondition(paperRegression::havePaperData)) {
    BOOST_TEST_MESSAGE("Testing all three published HKEX futures smile tables...");
    using namespace paperRegression;
    std::ifstream in(std::getenv("QL_FUTURES_SMILE_PAPER_DATA"));
    BOOST_REQUIRE_MESSAGE(in.is_open(), "cannot open the specified HKEX fixture");
    BOOST_REQUIRE_EQUAL(field<std::string>(in), "HKEX_FUTURES_SMILE_V1");
    const Smile::FitSettings settings = {field<Real>(in), field<Real>(in), field<Real>(in),
                                         field<Real>(in)};
    std::array<Size, 4> days{}, offset{};
    std::array<std::set<Size>, 4> observedSessions;
    std::array<Counts, 5> coverage{};
    for (Size w = 0; w < days.size(); ++w) {
        days[w] = field<Size>(in);
        BOOST_REQUIRE(days[w] > 0 && days[w] < 100);
        if (w > 1)
            offset[w] = offset[w - 1] + days[w - 1];
    }
    std::vector<Errors> daily(offset.back() + days.back());
    Errors sse{};
    std::array<Real, models> absolute{};
    const Size sections = field<Size>(in);
    BOOST_REQUIRE_EQUAL(sections, 250U);
    for (Size i = 0; i < sections; ++i) {
        const Size window = field<Size>(in), day = field<Size>(in);
        BOOST_REQUIRE(window < days.size() && day < days[window]);
        observedSessions[window].insert(day);
        const Time t = field<Real>(in);
        const Real f = field<Real>(in);
        const auto now = base(in);
        const int priorFlag = field<int>(in);
        BOOST_REQUIRE(priorFlag == 0 || priorFlag == 1);
        std::optional<Smile::BaseFit> prior;
        if (priorFlag)
            prior = base(in);
        const Size train = field<Size>(in), test = field<Size>(in);
        std::vector<Smile::CalibrationQuote> quotes;
        std::set<Real> fittedStrikes;
        for (Size j = 0; j < train; ++j) {
            const auto type = right(in);
            const Real strike = field<Real>(in);
            quotes.push_back({type, strike, quote(field<Real>(in))});
            fittedStrikes.insert(strike);
        }
        const Smile section(t, quote(f), now, std::move(quotes), settings, prior);
        ++coverage[window][1];
        coverage[window][2] += train;
        for (Size j = 0; j < test; ++j) {
            const auto type = right(in);
            const Real strike = field<Real>(in), target = field<Real>(in);
            BOOST_REQUIRE_EQUAL(fittedStrikes.count(strike), 0U);
            const std::array<Real, models> prices = {
                blackFormula(type, strike, f, now.blackVol * std::sqrt(t)),
                field<Real>(in),
                field<Real>(in),
                field<Real>(in),
                section.optionPrice(strike, type),
                field<Real>(in),
                field<Real>(in)};
            const Size side = type == Option::Call ? 0 : 1;
            ++coverage[window][3 + side];
            if (window == 0)
                continue; // March is reported separately.
            auto& session = daily[offset[window] + day];
            for (Size m = 0; m < models; ++m) {
                const Real error = prices[m] - target, square = error * error;
                absolute[m] += std::fabs(error);
                for (Size row : {side, Size(2)}) {
                    session[row][m] += square;
                    sse[row][m] += square;
                }
            }
        }
    }
    const std::array<Counts, 5> table1 = {{{20, 32, 752, 51, 82},
                                           {59, 80, 1702, 220, 150},
                                           {43, 58, 1002, 176, 159},
                                           {59, 80, 1307, 177, 271},
                                           {161, 218, 4011, 573, 580}}};
    for (Size w = 0; w < days.size(); ++w) {
        coverage[w][0] = observedSessions[w].size();
        if (w > 0)
            for (Size c = 0; c < 5; ++c)
                coverage[4][c] += coverage[w][c];
    }
    for (Size w = 0; w < coverage.size(); ++w)
        for (Size c = 0; c < 5; ++c)
            BOOST_CHECK_EQUAL(coverage[w][c], table1[w][c]);

    // Model order: Black, opening-adjusted Black, V3 anchor, fixed SVI, optimized V3,
    // SVI with V3 settings, independently tuned SVI. Sides are calls, puts and pooled.
    const Real table2[models][4] = {{59.77, 71.30, 65.82, 44.47}, {31.97, 46.27, 39.81, 28.07},
                                    {32.31, 38.98, 35.82, 23.27}, {33.32, 37.59, 35.53, 22.67},
                                    {32.81, 36.31, 34.61, 20.34}, {33.17, 36.15, 34.70, 20.35},
                                    {32.88, 36.17, 34.57, 20.55}};
    const Size n[] = {coverage[4][3], coverage[4][4], coverage[4][3] + coverage[4][4]};
    for (Size m = 0; m < models; ++m) {
        for (Size s = 0; s < sides; ++s)
            compare(std::sqrt(sse[s][m] / n[s]), table2[m][s]);
        compare(absolute[m] / n[2], table2[m][3]);
    }

    // The fixture supplies only the NumPy random draw multiplicities. Recompute errors,
    // paired reductions and percentile endpoints from actual model prices in this test.
    Sample sampled;
    for (Size draw = 0; draw < draws; ++draw) {
        Errors total{};
        for (Size w = 1; w < days.size(); ++w) {
            Size sum = 0;
            for (Size d = 0; d < days[w]; ++d) {
                const Size weight = field<Size>(in);
                sum += weight;
                const auto& day = daily[offset[w] + d];
                for (Size s = 0; s < sides; ++s)
                    for (Size m = 0; m < models; ++m)
                        total[s][m] += weight * day[s][m];
            }
            QL_REQUIRE(sum == days[w], "incorrect number of sessions in bootstrap draw");
        }
        for (Size s = 0; s < sides; ++s)
            for (Size m = 0; m < models; ++m)
                if (m != smileIndex)
                    sampled[s][m].push_back(reduction(total, s, m));
    }
    std::string trailing;
    BOOST_CHECK(!(in >> trailing));
    const Real table3[6][9] = {{45.11, 37.81, 52.58, 49.08, 42.65, 55.46, 47.41, 42.29, 52.84},
                               {-2.61, -9.40, 4.85, 21.53, 16.77, 28.28, 13.06, 9.77, 17.83},
                               {-1.53, -8.28, 5.42, 6.86, 1.11, 13.07, 3.38, 1.21, 6.33},
                               {1.54, -5.43, 8.56, 3.40, -3.63, 10.18, 2.58, 0.52, 5.06},
                               {1.09, 0.22, 2.35, -0.45, -1.10, 0.08, 0.25, -0.24, 0.88},
                               {0.21, -1.94, 2.85, -0.39, -2.68, 1.79, -0.12, -1.03, 0.82}};
    for (Size m = 0; m < models; ++m) {
        if (m == smileIndex)
            continue;
        const Size row = m < smileIndex ? m : m - 1;
        for (Size s = 0; s < sides; ++s) {
            auto& sample = sampled[s][m];
            std::sort(sample.begin(), sample.end());
            compare(reduction(sse, s, m), table3[row][3 * s]);
            compare(quantile(sample, 0.025), table3[row][3 * s + 1]);
            compare(quantile(sample, 0.975), table3[row][3 * s + 2]);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()
BOOST_AUTO_TEST_SUITE_END()
