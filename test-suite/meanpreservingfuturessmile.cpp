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
#include "utilities.hpp"
#include <ql/experimental/volatility/meanpreservingfuturessmilesection.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/quotes/simplequote.hpp>
#include <algorithm>
#include <array>
#include <cmath>

using namespace QuantLib;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)
BOOST_AUTO_TEST_SUITE(MeanPreservingFuturesSmileTests)

namespace {
    using Section = MeanPreservingFuturesSmileSection;
    const Section::BaseFit now = {0.19, 0.14, 0.29, -0.035, 6.0};
    const Section::BaseFit prior = {0.21, 0.13, 0.32, -0.025, 5.0};
    const Section::FitSettings fitSettings = {0.30, 0.10, 0.10, 0.80};
    const Time expiry = 15.0 / 365.0;

    Handle<Quote> premium(Real price) {
        return Handle<Quote>(ext::make_shared<SimpleQuote>(price));
    }

    // Artificial opening prices rounded to index points. Every intermediate
    // strike, including 19200, 20000 and 20800, is withheld from calibration.
    std::vector<Section::CalibrationQuote> openingQuotes() {
        const std::array<Real, 8> calls = {1554, 1200, 884, 616, 404, 249, 144, 78};
        const std::array<Real, 8> puts = {42, 88, 172, 304, 492, 737, 1032, 1366};
        std::vector<Section::CalibrationQuote> quotes;
        for (Size i = 0; i < calls.size(); ++i) {
            const Real strike = 18600.0 + 400.0 * i;
            quotes.push_back({Option::Call, strike, premium(calls[i])});
            quotes.push_back({Option::Put, strike, premium(puts[i])});
        }
        return quotes;
    }
}

BOOST_AUTO_TEST_CASE(testReferenceOpeningPrices) {
    BOOST_TEST_MESSAGE(
        "Testing held-out futures option prices against an independent calibration...");
    const Section currentOnly(expiry, premium(20000), now, openingQuotes(), fitSettings);
    const Section withPrior(expiry, premium(20000), now, openingQuotes(), fitSettings, prior);
    // Independent SciPy NNLS and 64-point quadrature. Prices are in index points.
    QL_CHECK_SMALL(currentOnly.atmLevel() - 20100.325964586333, 1e-8);
    QL_CHECK_SMALL(withPrior.atmLevel() - 20100.818066841253, 1e-8);
    const std::array<Real, 3> strikes = {19200, 20000, 20800};
    const std::array<Real, 3> calls = {1013.524720054, 474.334260459, 169.680678435};
    const std::array<Real, 3> puts = {113.284013079, 373.945156030, 869.252724436};
    for (Size i = 0; i < strikes.size(); ++i) {
        QL_CHECK_SMALL(currentOnly.optionPrice(strikes[i], Option::Call) - calls[i], 2e-6);
        QL_CHECK_SMALL(withPrior.optionPrice(strikes[i], Option::Put) - puts[i], 2e-6);
    }
}

BOOST_AUTO_TEST_CASE(testStrikeShapeAndImpliedVolatility) {
    BOOST_TEST_MESSAGE("Testing parity, strike convexity and Black implied volatility...");
    const Section section(expiry, premium(20000), now, openingQuotes(), fitSettings, prior);
    const Real discount = 0.971, f = section.atmLevel(), step = 100.0;
    Real prev = section.optionPrice(18000.0, Option::Call, discount), prevSlope = -discount;
    for (Real k = 18100.0; k <= 22000.0; k += step) {
        const Real call = section.optionPrice(k, Option::Call, discount);
        const Real put = section.optionPrice(k, Option::Put, discount);
        const Real slope = (call - prev) / step;
        BOOST_CHECK(slope <= 1e-11 && slope >= prevSlope - 1e-11);
        QL_CHECK_SMALL(call - put - discount * (f - k), 2e-8);
        BOOST_CHECK(call + 1e-8 >= discount * std::max<Real>(f - k, 0.0) &&
                    call <= discount * f + 1e-8);
        const Real sd = section.volatility(k) * std::sqrt(expiry);
        QL_CHECK_SMALL(blackFormula(Option::Call, k, f, sd, discount) - call, 1e-7);
        prev = call;
        prevSlope = slope;
    }
    QL_CHECK_SMALL(section.optionPrice(0, Option::Call, discount) - discount * f, 1e-10);
    QL_CHECK_SMALL(section.optionPrice(0, Option::Put), 1e-12);
}

BOOST_AUTO_TEST_CASE(testBlackAndDeterministicLimits) {
    BOOST_TEST_MESSAGE("Testing the Black and zero-variance limits of the futures smile...");
    const Real f = 100.0;
    for (Real vol : {0.0, 0.24}) {
        const Section::BaseFit base = {vol, vol, vol, 0.0, 0.0};
        std::vector<Section::CalibrationQuote> quotes;
        for (Real k : {90.0, 100.0, 110.0})
            for (Option::Type type : {Option::Call, Option::Put})
                quotes.push_back(
                    {type, k, premium(blackFormula(type, k, f, vol * std::sqrt(expiry)))});
        for (Real fraction : {0.0, 0.8}) {
            const Section section(expiry, premium(f), base, quotes, {0.3, 0.1, 0.1, fraction});
            QL_CHECK_SMALL(section.atmLevel() - f, 1e-10);
            QL_CHECK_SMALL(section.optionPrice(102, Option::Put) -
                               blackFormula(Option::Put, 102, f, vol * std::sqrt(expiry)),
                           1e-10);
            QL_CHECK_SMALL(section.volatility(100) - vol, 1e-9);
        }
    }
}

BOOST_AUTO_TEST_CASE(testMarketUpdates) {
    BOOST_TEST_MESSAGE("Testing recalibration when futures and option quotes change...");
    auto future = ext::make_shared<SimpleQuote>(20000);
    auto price = ext::make_shared<SimpleQuote>(616);
    auto quotes = openingQuotes();
    quotes[6].price = Handle<Quote>(price);
    RelinkableHandle<Quote> futureHandle(future);
    const Section section(expiry, futureHandle, now, quotes, fitSettings);
    const Real initial = section.optionPrice(20000);
    price->setValue(760);
    const Real bumped = section.optionPrice(20000);
    BOOST_CHECK(std::fabs(bumped - initial) > 1.0);
    Section rebuilt(expiry, futureHandle, now, quotes, fitSettings);
    QL_CHECK_SMALL(bumped - rebuilt.optionPrice(20000), 1e-9);
    price->reset();
    BOOST_CHECK_THROW(section.optionPrice(20000), Error);
    price->setValue(616);
    QL_CHECK_SMALL(section.optionPrice(20000) - initial, 1e-9);
    futureHandle.linkTo(ext::make_shared<SimpleQuote>(20125));
    BOOST_CHECK(std::fabs(section.optionPrice(20000) - initial) > 1.0);
}

BOOST_AUTO_TEST_CASE(testInvalidInputs) {
    BOOST_TEST_MESSAGE("Testing invalid futures smile inputs...");
    const auto forward = premium(20000);
    const auto quotes = openingQuotes();
    BOOST_CHECK_THROW(Section(0.0, forward, now, quotes, fitSettings), Error);
    BOOST_CHECK_THROW(Section(expiry, forward, now, {}, fitSettings), Error);
    BOOST_CHECK_THROW(Section(expiry, forward, now, {quotes.front()}, fitSettings), Error);
    const Section::FitSettings invalidRidge = {0.3, 0.1, 0.0, 0.8};
    BOOST_CHECK_THROW(Section(expiry, forward, now, quotes, invalidRidge), Error);
    const Section::BaseFit invalid = {0.19, 0.14, 0.29, -1.0, 6.0};
    BOOST_CHECK_THROW(Section(expiry, forward, now, quotes, fitSettings, invalid), Error);
    Section frozen(expiry, forward, now, quotes, fitSettings);
    frozen.freeze();
    BOOST_CHECK_THROW(frozen.optionPrice(20000), Error);
    frozen.unfreeze();
    BOOST_CHECK(frozen.optionPrice(20000) > 0.0);
    const Section missing(expiry, Handle<Quote>(), now, quotes, fitSettings);
    BOOST_CHECK_THROW(missing.atmLevel(), Error);
    const Section section(expiry, forward, now, quotes, fitSettings);
    BOOST_CHECK_THROW(section.volatility(0.0), Error);
    BOOST_CHECK_THROW(section.optionPrice(-1.0), Error);
    BOOST_CHECK_THROW(section.optionPrice(20000, Option::Call, 0.0), Error);
    auto negative = quotes;
    negative[0].price = premium(-1.0);
    const Section badPrice(expiry, forward, now, negative, fitSettings);
    BOOST_CHECK_THROW(badPrice.atmLevel(), Error);
}

BOOST_AUTO_TEST_SUITE_END()
BOOST_AUTO_TEST_SUITE_END()
