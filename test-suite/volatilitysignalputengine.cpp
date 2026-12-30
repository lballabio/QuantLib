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
#include <ql/exercise.hpp>
#include <ql/experimental/volatility/volatilitysignalputengine.hpp>
#include <ql/pricingengines/vanilla/analyticeuropeanengine.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <boost/test/unit_test.hpp>
#include <limits>

using namespace QuantLib;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)
BOOST_AUTO_TEST_SUITE(VolatilitySignalPutEngineTests)

namespace {
    struct SignalPutMarket {
        Date today = Settings::instance().evaluationDate();
        Date expiry = today + 180;
        ext::shared_ptr<SimpleQuote> spot = ext::make_shared<SimpleQuote>(100.0);
        ext::shared_ptr<SimpleQuote> low = ext::make_shared<SimpleQuote>(0.10);
        ext::shared_ptr<SimpleQuote> high = ext::make_shared<SimpleQuote>(0.40);
        ext::shared_ptr<SimpleQuote> probability = ext::make_shared<SimpleQuote>(0.15);
        ext::shared_ptr<SimpleQuote> rate = ext::make_shared<SimpleQuote>(0.0);
        ext::shared_ptr<SimpleQuote> yield = ext::make_shared<SimpleQuote>(0.0);
        Handle<YieldTermStructure> r{flatRate(today - 30, rate, Actual360())};
        Handle<YieldTermStructure> q{flatRate(today - 30, yield, Actual365Fixed())};
        ext::shared_ptr<PricingEngine> engine = ext::make_shared<VolatilitySignalPutEngine>(
            Handle<Quote>(spot), q, r, Handle<Quote>(low), Handle<Quote>(high),
            Handle<Quote>(probability), Actual360());
        ext::shared_ptr<PlainVanillaPayoff> payoff =
            ext::make_shared<PlainVanillaPayoff>(Option::Put, 90.0);
        ext::shared_ptr<Exercise> exercise = ext::make_shared<EuropeanExercise>(expiry);
        VanillaOption put{payoff, exercise};

        SignalPutMarket() { put.setPricingEngine(engine); }

        // Independent engines with curves rebased to the valuation date.
        Real singleRegimePrice(Volatility vol) const {
            const Date valuation = Settings::instance().evaluationDate();
            auto process = ext::make_shared<BlackScholesMertonProcess>(
                Handle<Quote>(spot),
                Handle<YieldTermStructure>(flatRate(valuation, yield, Actual365Fixed())),
                Handle<YieldTermStructure>(flatRate(valuation, rate, Actual360())),
                Handle<BlackVolTermStructure>(flatVol(valuation, vol, Actual360())));
            VanillaOption option(payoff, exercise);
            option.setPricingEngine(ext::make_shared<AnalyticEuropeanEngine>(process));
            return option.NPV();
        }
    };
}

BOOST_AUTO_TEST_CASE(testPostSignalPrices) {
    BOOST_TEST_MESSAGE("Testing conditional European put prices after a volatility signal...");

    SignalPutMarket m;
    // Analytic reference values for six months, S=100, K=90 and zero carry.
    struct Case { Probability probability; Real expected; };
    const Case cases[] = {{0.15,   1.13252729634688},  // calm
                          {0.80,   5.16905841414231},  // stress
                          {0.475,  3.15079285524459},  // equal signal probabilities
                          {0.3125, 2.14166007579573},  // half response, calm
                          {0.6375, 4.15992563469345}}; // half response, stress
    for (const auto& c : cases) {
        m.probability->setValue(c.probability);
        QL_CHECK_SMALL(m.put.NPV() - c.expected, 1.0e-11);
    }
}

BOOST_AUTO_TEST_CASE(testMarketUpdatesAndDelta) {
    BOOST_TEST_MESSAGE("Testing quote updates, curve rebasing and conditional spot delta...");

    SignalPutMarket m;
    auto checkMixture = [&]() {
        const Probability p = m.probability->value();
        const Real expected = (1.0 - p) * m.singleRegimePrice(m.low->value()) +
                              p * m.singleRegimePrice(m.high->value());
        QL_CHECK_SMALL(m.put.NPV() - expected, 1.0e-11);
    };
    checkMixture();
    m.rate->setValue(0.035);
    checkMixture();
    m.yield->setValue(0.012);
    checkMixture();
    m.low->setValue(0.18);
    checkMixture();
    m.high->setValue(0.52);
    checkMixture();
    m.spot->setValue(95.0);
    checkMixture();
    Settings::instance().evaluationDate() = m.today + 40;
    checkMixture();
    BOOST_CHECK_EQUAL(m.put.valuationDate(), m.today + 40);

    const Real s = m.spot->value(), bump = 1.0e-3, analyticDelta = m.put.delta();
    m.spot->setValue(s + bump);
    const Real up = m.put.NPV();
    m.spot->setValue(s - bump);
    const Real down = m.put.NPV();
    QL_CHECK_SMALL(analyticDelta - (up - down) / (2.0 * bump), 1.0e-8);
}

BOOST_AUTO_TEST_CASE(testDegenerateRegimes) {
    BOOST_TEST_MESSAGE("Testing pure regimes, equal volatilities and deterministic payoffs...");

    SignalPutMarket m;
    m.probability->setValue(0.0);
    QL_CHECK_SMALL(m.put.NPV() - m.singleRegimePrice(0.10), 1.0e-11);
    m.probability->setValue(1.0);
    QL_CHECK_SMALL(m.put.NPV() - m.singleRegimePrice(0.40), 1.0e-11);
    m.low->setValue(0.40);
    m.probability->setValue(0.32);
    QL_CHECK_SMALL(m.put.NPV() - m.singleRegimePrice(0.40), 1.0e-11);
    m.low->setValue(0.0);
    m.high->setValue(0.0);
    m.spot->setValue(80.0);
    QL_CHECK_SMALL(m.put.NPV() - 10.0, 1.0e-12);
    QL_CHECK_SMALL(m.put.delta() + 1.0, 1.0e-12);
    VanillaOption zeroStrike(ext::make_shared<PlainVanillaPayoff>(Option::Put, 0.0), m.exercise);
    zeroStrike.setPricingEngine(m.engine);
    QL_CHECK_SMALL(zeroStrike.NPV(), 1.0e-12);
    Settings::instance().evaluationDate() = m.expiry + 1;
    QL_CHECK_SMALL(m.put.NPV(), 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testInvalidInputs) {
    BOOST_TEST_MESSAGE("Testing unsupported exercises, payoffs and invalid market inputs...");

    SignalPutMarket m;
    VanillaOption call(ext::make_shared<PlainVanillaPayoff>(Option::Call, 90.0), m.exercise);
    call.setPricingEngine(m.engine);
    BOOST_CHECK_THROW(call.NPV(), Error);
    VanillaOption digital(ext::make_shared<CashOrNothingPayoff>(Option::Put, 90.0, 1.0),
                          m.exercise);
    digital.setPricingEngine(m.engine);
    BOOST_CHECK_THROW(digital.NPV(), Error);
    VanillaOption american(m.payoff, ext::make_shared<AmericanExercise>(m.today, m.expiry));
    american.setPricingEngine(m.engine);
    BOOST_CHECK_THROW(american.NPV(), Error);

    m.probability->setValue(-0.01);
    BOOST_CHECK_THROW(m.put.NPV(), Error);
    m.probability->setValue(1.01);
    BOOST_CHECK_THROW(m.put.NPV(), Error);
    m.probability->setValue(0.15);
    m.low->setValue(-0.1);
    BOOST_CHECK_THROW(m.put.NPV(), Error);
    m.low->setValue(0.41);
    BOOST_CHECK_THROW(m.put.NPV(), Error);
    m.low->setValue(0.10);
    m.high->setValue(std::numeric_limits<double>::infinity());
    BOOST_CHECK_THROW(m.put.NPV(), Error);
    m.high->setValue(0.40);
    m.spot->setValue(0.0);
    BOOST_CHECK_THROW(m.put.NPV(), Error);
    m.spot->setValue(100.0);
    QL_CHECK_SMALL(m.put.NPV() - 1.13252729634688, 1.0e-11);
}

BOOST_AUTO_TEST_SUITE_END()
BOOST_AUTO_TEST_SUITE_END()
