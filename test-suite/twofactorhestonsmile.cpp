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
#include <ql/experimental/volatility/twofactorhestonsmileengine.hpp>
#include <ql/instruments/payoffs.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/pricingengines/vanilla/analytichestonengine.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>

using namespace QuantLib;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)
BOOST_AUTO_TEST_SUITE(TwoFactorHestonSmileTests)

namespace {
    using Smile = TwoFactorHestonSmile;
    const Smile::Factor zeroFactor = {0.0, 0.0, 1.0, 0.0, 0.0};

    Smile::MarginalGrid exampleGrid(Real w) {
        return {{0.5, 1.0}, {0.0, 0.8, 1.0, 1.2, 2.0},
                {{1.0, 0.2, 0.1, 0.0, 0.0}, {1.0, 0.3, 0.2, 0.1, 0.0}}, w};
    }
}

BOOST_AUTO_TEST_CASE(testOneFactorReduction) {
    BOOST_TEST_MESSAGE("Testing reduction to QuantLib's analytic Heston engine...");
    const Date today = Settings::instance().evaluationDate();
    const DayCounter dc = Actual365Fixed();
    const Handle<Quote> spot(ext::make_shared<SimpleQuote>(100.0));
    const Handle<YieldTermStructure> rf(flatRate(today, 0.025, dc)), q(flatRate(today, 0.01, dc));
    const Smile::Factor f = {0.04, 0.06, 1.4, 0.55, -0.72};
    auto process = ext::make_shared<HestonProcess>(rf, q, spot, f.v0, f.kappa, f.theta,
                                                   f.sigma, f.rho);
    auto standard = ext::make_shared<AnalyticHestonEngine>(ext::make_shared<HestonModel>(process));
    auto model = ext::make_shared<TwoFactorHestonSmileEngine>(
        spot, rf, q, Smile(f, zeroFactor, {}));
    const auto exercise = ext::make_shared<EuropeanExercise>(today+180);
    for (auto type : {Option::Call, Option::Put}) {
        for (Real strike : {85.0, 100.0, 120.0}) {
            VanillaOption option(ext::make_shared<PlainVanillaPayoff>(type, strike), exercise);
            option.setPricingEngine(standard);
            const Real expected = option.NPV();
            option.setPricingEngine(model);
            QL_CHECK_SMALL(option.NPV()-expected, 1e-8);
        }
    }
}

BOOST_AUTO_TEST_CASE(testFactorClocksAndDeterministicLimit) {
    BOOST_TEST_MESSAGE("Testing both factor clocks, their tails, and deterministic variance...");
    const Smile::Factor slow = {0.04, 0.06, 2.0, 0.0, 0.0};
    const Smile::Factor fast = {0.03, 0.01, 8.0, 0.0, 0.0};
    const Smile smile(slow, fast, {}, {{0.2,0.5,2.0},{0.5,2.0,0.5}});
    struct Case { Time t, s, f; };
    for (const auto& c : std::vector<Case>{{0.1,0.05,0.2},{0.4,0.5,0.5},{0.8,1.0,0.85}}) {
        const Real variance = 0.06*c.s - 0.02*(1.0-std::exp(-2.0*c.s))/2.0 +
                              0.01*c.f + 0.02*(1.0-std::exp(-8.0*c.f))/8.0 + 0.001;
        const Real expected = blackFormula(Option::Put, 103.0, 100.0, std::sqrt(variance), 0.98);
        const Real actual = smile.price(Option::Put, 100.0, 103.0, c.t, 0.98, 0.001);
        QL_CHECK_SMALL(actual - expected, 1e-12);
    }
}

BOOST_AUTO_TEST_CASE(testTransformWithAllChannels) {
    BOOST_TEST_MESSAGE("Testing the compensated transform against a Riccati inversion...");
    const Smile smile({0.04,0.05,1.7,0.45,-0.6}, {0.02,0.015,14.0,0.8,-0.25},
                      {0.017,1.45,15.0,9.0,18.0}, {{0.2,0.8,1.3},{0.7,1.2,0.9}});
    // DOP853 Riccati integration with cash/share probability inversion, cutoffs 160 and 280.
    const Real call = smile.price(Option::Call, 103.0, 100.0, 0.35, 0.98, 0.0004);
    const Real put = smile.price(Option::Put, 103.0, 100.0, 0.35, 0.98, 0.0004);
    QL_CHECK_SMALL(call-7.598709984962, 2e-9);
    QL_CHECK_SMALL(call-put-0.98*3.0, 1e-12);
}

BOOST_AUTO_TEST_CASE(testLowVolatilityAndShortDatedWings) {
    BOOST_TEST_MESSAGE("Testing the low-volatility limit and oscillatory short-dated wings...");
    const Smile narrow({0.0001,0.0002,1.4,0.01,-0.72}, zeroFactor, {});
    const Time day = 1.0/365.0;
    // Cash/share Riccati inversion, with cutoffs 18,000 and 35,000.
    QL_CHECK_SMALL(narrow.price(Option::Call, 100.0, 100.0, day)-0.0208994624717684, 2e-11);
    QL_CHECK_SMALL(narrow.price(Option::Call, 100.0, 130.0, day), 1e-9);
    const Smile regular({0.04,0.06,1.4,0.55,-0.72}, zeroFactor, {});
    QL_CHECK_SMALL(regular.price(Option::Put, 100.0, 20.0, day), 1e-9);
}

BOOST_AUTO_TEST_CASE(testMarginalGridAndMixture) {
    BOOST_TEST_MESSAGE("Testing marginal interpolation, wings, and the affine mixture...");
    const Smile grid(zeroFactor, zeroFactor, {}, {}, exampleGrid(0.0));
    QL_CHECK_SMALL(grid.price(Option::Call,100,90,0.25)-12.5, 1e-12);
    QL_CHECK_SMALL(grid.price(Option::Call,100,110,0.75)-10.0, 1e-12);
    QL_CHECK_SMALL(grid.price(Option::Put,100,110,1.5)-25.0, 1e-12);
    QL_CHECK_SMALL(grid.price(Option::Call,100,205,0.7), 1e-12);
    QL_CHECK_SMALL(grid.price(Option::Put,100,205,0.7,0.98)-0.98*105.0, 1e-12);
    QL_CHECK_SMALL(grid.price(Option::Call,100,0,0.7,0.98)-98.0, 1e-12);
    QL_CHECK_SMALL(grid.price(Option::Call,100,90,0.0)-10.0, 1e-12);
    const Smile::Factor slow = {0.04,0.04,1.0,0.0,0.0};
    const Smile mix(slow,zeroFactor,{}, {},exampleGrid(0.35));
    const Real black = blackFormula(Option::Call, 110.0, 100.0, 0.2*std::sqrt(0.75), 0.98);
    QL_CHECK_SMALL(mix.price(Option::Call,100,110,0.75,0.98)-(0.35*black+0.65*9.8), 1e-12);
}

BOOST_AUTO_TEST_CASE(testScheduledEventsAndMarketUpdates) {
    BOOST_TEST_MESSAGE("Testing event windows and repricing after observable market updates...");
    const Date today = Settings::instance().evaluationDate();
    const DayCounter dc = Actual365Fixed();
    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto rate = ext::make_shared<SimpleQuote>(0.0);
    RelinkableHandle<YieldTermStructure> q(flatRate(today, 0.0, dc));
    Handle<YieldTermStructure> rf(flatRate(today, rate, dc));
    const Smile smile(zeroFactor,zeroFactor,{});
    using Event = TwoFactorHestonSmileEngine::VarianceEvent;
    const std::vector<Event> events = {{today+6,4,0.04,0.75},{today-1,2,0.10,1.0}};
    auto engine = ext::make_shared<TwoFactorHestonSmileEngine>(
        Handle<Quote>(spot), rf, q, smile, events);
    const auto payoff = ext::make_shared<PlainVanillaPayoff>(Option::Call,100.0);
    for (const auto& item : std::vector<std::pair<Integer,Real>>{{2,0.0},{4,0.005},{6,0.04}}) {
        VanillaOption option(payoff,ext::make_shared<EuropeanExercise>(today+item.first));
        option.setPricingEngine(engine);
        const Real expected = blackFormula(Option::Call, 100.0, 100.0, std::sqrt(item.second));
        QL_CHECK_SMALL(option.NPV()-expected, 1e-12);
    }
    const Date expiry = today+7;
    VanillaOption option(payoff,ext::make_shared<EuropeanExercise>(expiry));
    option.setPricingEngine(engine);
    const Real original = option.NPV();
    spot->setValue(105.0);
    BOOST_CHECK_GT(option.NPV(), original);
    auto expected = [&]() -> Real {
        const Real df = rf->discount(expiry);
        return blackFormula(Option::Call,100.0,105.0*q->discount(expiry)/df,0.2,df);
    };
    rate->setValue(0.05);
    QL_CHECK_SMALL(option.NPV()-expected(), 1e-12);
    q.linkTo(flatRate(today,0.03,dc));
    QL_CHECK_SMALL(option.NPV()-expected(), 1e-12);
}

BOOST_AUTO_TEST_CASE(testInputValidation) {
    BOOST_TEST_MESSAGE("Testing invalid factors, clocks, marginal grids, and exercises...");
    auto f = zeroFactor;
    f.rho = 1.2;
    BOOST_CHECK_THROW(Smile(f,zeroFactor,{}), Error);
    BOOST_CHECK_THROW(Smile(zeroFactor,zeroFactor,{},{{0.2,0.0,1.0}}), Error);
    auto g = exampleGrid(0.35);
    g.calls[0][2] = 0.17;
    BOOST_CHECK_THROW(Smile(zeroFactor,zeroFactor,{}, {},g), Error);
    g = exampleGrid(0.35);
    g.calls[1][2] = 0.05;
    BOOST_CHECK_THROW(Smile(zeroFactor,zeroFactor,{}, {},g), Error);
    const Smile smile(zeroFactor,zeroFactor,{});
    BOOST_CHECK_THROW(smile.price(Option::Call,100.0,-1.0,1.0), Error);
    const Date today = Settings::instance().evaluationDate();
    const Handle<YieldTermStructure> rf(flatRate(today,0.0,Actual365Fixed()));
    auto engine = ext::make_shared<TwoFactorHestonSmileEngine>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)),rf,rf,smile);
    VanillaOption option(ext::make_shared<PlainVanillaPayoff>(Option::Call,100.0),
                         ext::make_shared<AmericanExercise>(today,today+30));
    option.setPricingEngine(engine);
    BOOST_CHECK_THROW(option.NPV(), Error);
}

BOOST_AUTO_TEST_SUITE_END()
BOOST_AUTO_TEST_SUITE_END()
