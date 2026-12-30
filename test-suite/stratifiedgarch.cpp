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
#include <ql/pricingengines/blackformula.hpp>
#include <ql/pricingengines/vanilla/stratifiedgarchengine.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/time/calendars/weekendsonly.hpp>

using namespace QuantLib;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(StratifiedGarchTests)

namespace {

    struct Market {
        Date today = Date(5, January, 2024); // Friday
        WeekendsOnly calendar;
        RelinkableHandle<Quote> forward = makeQuoteHandle(100.0);
        RelinkableHandle<Quote> fast = makeQuoteHandle(0.0004);
        RelinkableHandle<Quote> slow = makeQuoteHandle(0.0001);
        RelinkableHandle<Quote> state = makeQuoteHandle(-0.07);
        RelinkableHandle<YieldTermStructure> curve{flatRate(today, 0.0, Actual365Fixed())};

        StratifiedGarchEngine::Variance variance{fast, slow, 1e-5, 1e-5, 0.84,
                                                 60.0, 1.5,  0.90, 0.98, 0.35};
        StratifiedGarchEngine::Premium premium{state, 0.12, 0.90, 0.15};
        StratifiedGarchEngine::Stress stress{0.07, 3.0, 1.7};

        Market() { Settings::instance().evaluationDate() = today; }

        ext::shared_ptr<StratifiedGarchEngine> engine(Size paths, std::uint32_t seed = 42) const {
            return ext::make_shared<StratifiedGarchEngine>(forward, curve, calendar, variance,
                                                           premium, stress, paths, seed);
        }

        Real price(Option::Type type,
                   Real strike,
                   Integer days,
                   Size paths,
                   std::uint32_t seed = 42) const {
            const Date expiry = calendar.advance(today, days, Days);
            VanillaOption option(ext::make_shared<PlainVanillaPayoff>(type, strike),
                                 ext::make_shared<EuropeanExercise>(expiry));
            option.setPricingEngine(engine(paths, seed));
            return option.NPV();
        }
    };

}

BOOST_AUTO_TEST_CASE(testSingleSession) {
    BOOST_TEST_MESSAGE("Testing analytic GARCH mixture prices over a weekend...");

    Market m;
    // Direct integration of the two truncated lognormal moments, F = 100 and K = 98.
    const Real expected = 0.159269284615823;
    QL_CHECK_SMALL(m.price(Option::Put, 98.0, 1, 1) - expected, 1e-12);
    QL_CHECK_SMALL(m.price(Option::Call, 98.0, 1, 128, 123) - (expected + 2.0), 1e-12);

    // At either endpoint, standardizing the sole component gives a standard normal.
    for (Real p : std::vector<Real>{0.0, 1.0}) {
        m.stress.probability = p;
        const Real sd = std::sqrt((0.65 * 0.0004 + 0.35 * 0.0001) * std::exp(0.05));
        const Real black = blackFormula(Option::Put, 98.0, 100.0, sd);
        QL_CHECK_SMALL(m.price(Option::Put, 98.0, 1, 1) - black, 1e-12);
    }
}

BOOST_AUTO_TEST_CASE(testTwoSessions) {
    BOOST_TEST_MESSAGE("Testing stratified GARCH prices against Gauss-Hermite quadrature...");

    Market m;
    // Tensor Gauss-Hermite integration over the first return and premium
    // shocks, separately for each mixture component (96 and 128 nodes per axis).
    const Real expected = 0.331351721917285;
    QL_CHECK_SMALL(m.price(Option::Put, 98.0, 2, 16384) - expected, 1e-4);
}

BOOST_AUTO_TEST_CASE(testConstantVariance) {
    BOOST_TEST_MESSAGE("Testing stratified GARCH against constant-variance mixture prices...");

    Market m;
    m.slow.linkTo(ext::make_shared<SimpleQuote>(0.0004));
    m.variance.alpha = 0.0;
    m.variance.omega = (1.0 - m.variance.beta) * 0.0004;
    m.premium = {makeQuoteHandle(0.0), 0.0, 0.0, 0.0};

    // With constant variance, conditioning on the binomial number of stress
    // events gives a finite sum of Black prices. At six sessions one event
    // indicator is sampled after the four stratified indicators.
    QL_CHECK_SMALL(m.price(Option::Put, 98.0, 5, 16384) - 0.969988844176059, 1e-3);
    QL_CHECK_SMALL(m.price(Option::Put, 98.0, 6, 16384) - 1.120185156747684, 2e-3);

    m.stress.probability = 0.0;
    const Real black = blackFormula(Option::Put, 98.0, 100.0, std::sqrt(5 * 0.0004));
    QL_CHECK_SMALL(m.price(Option::Put, 98.0, 5, 16384) - black, 1e-3);
}

BOOST_AUTO_TEST_CASE(testParityAndConvexity) {
    BOOST_TEST_MESSAGE("Testing put-call parity and strike convexity on a finite GARCH grid...");

    Market m;
    m.curve.linkTo(flatRate(m.today, 0.05, Actual365Fixed()));
    const DiscountFactor df = m.curve->discount(m.calendar.advance(m.today, 5, Days));
    const Real put = m.price(Option::Put, 98.0, 5, 256, 0);
    const Real call = m.price(Option::Call, 98.0, 5, 256, 0);
    QL_CHECK_SMALL(call - put - 2.0 * df, 1e-12);
    const Real left = m.price(Option::Put, 97.0, 5, 256, 0);
    const Real right = m.price(Option::Put, 99.0, 5, 256, 0);
    BOOST_CHECK(left < put && put < right);
    BOOST_CHECK(put - left <= right - put);
    BOOST_CHECK(right - put <= df);
}

BOOST_AUTO_TEST_CASE(testSamplingRules) {
    BOOST_TEST_MESSAGE("Testing four GARCH quadrature rules against archived put prices...");

    // Berrada (2026), BG070-JCF-1, five-session spike state, first test seed.
    // Reference prices are k1 and k5 in study/jcf070/mesures_cpu/prices.csv
    // at revision 93aec47c18 of malikberrada/GARCH-Sobol-TXO-Pricing.
    using Engine = StratifiedGarchEngine;
    using Sampling = Engine::Sampling;
    Market m;
    const Real omega = 9.254393867749946e-7, alpha = 5.378280945207748e-6;
    const Real beta = 0.8610760529014042, gamma = 130.67089054145006;
    const Real h = (omega + alpha) / (1.0 - beta - alpha * gamma * gamma);
    const Engine::Variance variance{makeQuoteHandle(4.35 * h),
                                    makeQuoteHandle(1.18 * h),
                                    omega,
                                    alpha,
                                    beta,
                                    gamma,
                                    1.0644579547927429,
                                    0.932,
                                    0.995,
                                    0.35};
    const Engine::Premium premium{makeQuoteHandle(0.47), 0.19937321419960974, 0.90, 0.15};
    const Engine::Stress stress{0.127, 4.5, 2.62};
    const Date expiry = m.calendar.advance(m.today, 5, Days);
    const struct {
        Sampling rule;
        Real first, fifth;
    } cases[] = {{Sampling::Stratified, 127.99185639692959, 831.0680642682239},
                 {Sampling::StratifiedAntithetic, 128.62908304365354, 831.6067951751905},
                 {Sampling::Sobol, 128.92197367321575, 831.6230035179472},
                 {Sampling::SobolAntithetic, 128.15261794647137, 831.0256846242878}};
    for (const auto& c : cases) {
        Engine engine(makeQuoteHandle(40000.0), m.curve, m.calendar, variance, premium, stress,
                      16384, 1764327065U, c.rule, Engine::ForwardAdjustment::Unadjusted);
        const auto puts = engine.prices(Option::Put, expiry, {36200.0, 39800.0});
        BOOST_REQUIRE_EQUAL(puts.size(), 2U);
        QL_CHECK_SMALL(puts[0] - c.first, 1e-8);
        QL_CHECK_SMALL(puts[1] - c.fifth, 1e-8);
    }
}

BOOST_AUTO_TEST_CASE(testStrikeBatch) {
    BOOST_TEST_MESSAGE("Testing batched GARCH prices against individual vanilla options...");

    Market m;
    m.curve.linkTo(flatRate(m.today, 0.05, Actual365Fixed()));
    const auto engine = m.engine(256, 0);
    const std::vector<Real> strikes = {101.0, 98.0, 101.0};
    for (Integer days : {1, 3, 6}) {
        const auto expiry = m.calendar.advance(m.today, days, Days);
        for (auto type : {Option::Call, Option::Put}) {
            const auto batch = engine->prices(type, expiry, strikes);
            BOOST_REQUIRE_EQUAL(batch.size(), strikes.size());
            for (Size i = 0; i < strikes.size(); ++i)
                QL_CHECK_SMALL(batch[i] - m.price(type, strikes[i], days, 256, 0), 1e-12);
        }
    }
}

BOOST_AUTO_TEST_CASE(testMarketUpdates) {
    BOOST_TEST_MESSAGE("Testing market updates for the stratified GARCH engine...");

    Market m;
    VanillaOption option(ext::make_shared<PlainVanillaPayoff>(Option::Put, 98.0),
                         ext::make_shared<EuropeanExercise>(m.calendar.advance(m.today, 3, Days)));
    option.setPricingEngine(m.engine(256));
    Real previous = option.NPV();
    const auto checkUpdate = [&]() {
        const Real current = option.NPV();
        BOOST_CHECK(current != previous);
        QL_CHECK_SMALL(current - m.price(Option::Put, 98.0, 3, 256), 1e-12);
        previous = current;
    };
    m.forward.linkTo(ext::make_shared<SimpleQuote>(101.0));
    checkUpdate();
    m.fast.linkTo(ext::make_shared<SimpleQuote>(0.0003));
    checkUpdate();
    m.slow.linkTo(ext::make_shared<SimpleQuote>(0.0002));
    checkUpdate();
    m.state.linkTo(ext::make_shared<SimpleQuote>(0.2));
    checkUpdate();
    m.curve.linkTo(flatRate(m.today, 0.03, Actual365Fixed()));
    checkUpdate();
}

BOOST_AUTO_TEST_CASE(testInvalidInputs) {
    BOOST_TEST_MESSAGE("Testing invalid stratified GARCH inputs and payoffs...");

    Market m;
    BOOST_CHECK_THROW(m.engine(0), Error);
    BOOST_CHECK_THROW(m.engine(31), Error);
    BOOST_CHECK_THROW(m.engine(Size(1) << 31), Error);
    BOOST_CHECK_THROW(m.engine(16)->prices(Option::Put, m.today + 3, {}), Error);
    BOOST_CHECK_THROW(m.engine(16)->prices(Option::Put, m.today + 3, {-1.0}), Error);
    BOOST_CHECK_THROW(m.price(Option::Put, 98.0, 5, 8), Error);
    VanillaOption saturday(ext::make_shared<PlainVanillaPayoff>(Option::Put, 100.0),
                           ext::make_shared<EuropeanExercise>(m.today + 1));
    saturday.setPricingEngine(m.engine(256));
    BOOST_CHECK_THROW(saturday.NPV(), Error);

    VanillaOption american(ext::make_shared<PlainVanillaPayoff>(Option::Call, 100.0),
                           ext::make_shared<AmericanExercise>(m.today, m.today + 10));
    american.setPricingEngine(m.engine(256));
    BOOST_CHECK_THROW(american.NPV(), Error);
    VanillaOption digital(ext::make_shared<CashOrNothingPayoff>(Option::Put, 100.0, 1.0),
                          ext::make_shared<EuropeanExercise>(m.today + 10));
    digital.setPricingEngine(m.engine(256));
    BOOST_CHECK_THROW(digital.NPV(), Error);

    m.stress.probability = 1.01;
    BOOST_CHECK_THROW(m.engine(256), Error);
    m.stress.probability = 0.07;
    m.variance.fastPersistence = 0.1; // Would make the fast variance lag negative.
    BOOST_CHECK_THROW(m.engine(256), Error);
    m.variance.fastPersistence = 0.90;
    m.fast.linkTo(ext::make_shared<SimpleQuote>(-0.01));
    BOOST_CHECK_THROW(m.price(Option::Put, 98.0, 2, 256), Error);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
