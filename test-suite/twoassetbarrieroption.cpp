/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2012 StatPro Italia srl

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
#include <ql/instruments/twoassetbarrieroption.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <ql/pricingengines/barrier/analytictwoassetbarrierengine.hpp>
#include <ql/pricingengines/vanilla/analyticeuropeanengine.hpp>
#include <ql/shared_ptr.hpp>
#include <ql/termstructures/volatility/equityfx/blackvariancesurface.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/calendars/target.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/quotes/simplequote.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(TwoAssetBarrierOptionTests)

struct OptionData {
    Barrier::Type barrierType;
    Option::Type type;
    Real barrier;
    Real strike;
    Real s1;       // spot
    Rate q1;       // dividend
    Volatility v1; // volatility
    Real s2;
    Rate q2;
    Volatility v2;
    Real correlation;
    Rate r;        // risk-free rate
    Real result;   // result
};


BOOST_AUTO_TEST_CASE(testHaugValues) {

    BOOST_TEST_MESSAGE("Testing two-asset barrier options against Haug's values...");

    OptionData values[] = {
        /* The data below are from
          "Option pricing formulas", E.G. Haug, McGraw-Hill 1998
        */
        { Barrier::DownOut, Option::Call, 95, 90,
          100.0, 0.0, 0.2, 100.0, 0.0, 0.2, 0.5, 0.08, 6.6592 },
        { Barrier::UpOut, Option::Call, 105, 90,
          100.0, 0.0, 0.2, 100.0, 0.0, 0.2, -0.5, 0.08, 4.6670 },
        { Barrier::DownOut, Option::Put, 95, 90,
          100.0, 0.0, 0.2, 100.0, 0.0, 0.2, -0.5, 0.08, 0.6184 },
        { Barrier::UpOut, Option::Put, 105, 100,
          100.0, 0.0, 0.2, 100.0, 0.0, 0.2, 0.0, 0.08, 0.8246 }
    };

    DayCounter dc = Actual360();
    Calendar calendar = TARGET();
    Date today = Date::todaysDate();
    Date maturity = today + 180;
    ext::shared_ptr<Exercise> exercise(new EuropeanExercise(maturity));

    ext::shared_ptr<SimpleQuote> r(new SimpleQuote);
    auto rTS = flatRate(today, r, dc);

    ext::shared_ptr<SimpleQuote> s1(new SimpleQuote);
    ext::shared_ptr<SimpleQuote> q1(new SimpleQuote);
    auto qTS1 = flatRate(today, q1, dc);
    ext::shared_ptr<SimpleQuote> vol1(new SimpleQuote);
    auto volTS1 = flatVol(today, vol1, dc);

    ext::shared_ptr<BlackScholesMertonProcess> process1(
        new BlackScholesMertonProcess(Handle<Quote>(s1),
                                      Handle<YieldTermStructure>(qTS1),
                                      Handle<YieldTermStructure>(rTS),
                                      Handle<BlackVolTermStructure>(volTS1)));

    ext::shared_ptr<SimpleQuote> s2(new SimpleQuote);
    ext::shared_ptr<SimpleQuote> q2(new SimpleQuote);
    auto qTS2 = flatRate(today, q2, dc);
    ext::shared_ptr<SimpleQuote> vol2(new SimpleQuote);
    auto volTS2 = flatVol(today, vol2, dc);

    ext::shared_ptr<BlackScholesMertonProcess> process2(
        new BlackScholesMertonProcess(Handle<Quote>(s2),
                                      Handle<YieldTermStructure>(qTS2),
                                      Handle<YieldTermStructure>(rTS),
                                      Handle<BlackVolTermStructure>(volTS2)));

    ext::shared_ptr<SimpleQuote> rho(new SimpleQuote);

    ext::shared_ptr<PricingEngine> engine(
                       new AnalyticTwoAssetBarrierEngine(process1, process2,
                                                         Handle<Quote>(rho)));

    for (auto& value : values) {

        s1->setValue(value.s1);
        q1->setValue(value.q1);
        vol1->setValue(value.v1);

        s2->setValue(value.s2);
        q2->setValue(value.q2);
        vol2->setValue(value.v2);

        rho->setValue(value.correlation);

        r->setValue(value.r);

        ext::shared_ptr<StrikedTypePayoff> payoff(new PlainVanillaPayoff(value.type, value.strike));

        TwoAssetBarrierOption barrierOption(value.barrierType, value.barrier, payoff, exercise);
        barrierOption.setPricingEngine(engine);

        Real calculated = barrierOption.NPV();
        Real expected = value.result;
        Real error = std::fabs(calculated-expected);
        Real tolerance = 4.0e-3;
        if (error > tolerance) {
            BOOST_ERROR("failed to reproduce expected price"
                        << "\n    expected:   " << expected
                        << "\n    calculated: " << calculated
                        << "\n    tolerance:  " << tolerance
                        << "\n    error:      " << error);
        }
    }
}

BOOST_AUTO_TEST_CASE(testInOutParityWithDividends) {

    BOOST_TEST_MESSAGE("Testing two-asset barrier in-out parity with dividends...");

    DayCounter dc = Actual360();
    Date today = Date(15, January, 2026);
    Settings::instance().evaluationDate() = today;
    ext::shared_ptr<Exercise> exercise(new EuropeanExercise(today + 365));

    auto s1 = ext::make_shared<SimpleQuote>(100.0);
    ext::shared_ptr<SimpleQuote> q1(new SimpleQuote);
    auto s2 = ext::make_shared<SimpleQuote>(100.0);
    ext::shared_ptr<SimpleQuote> rho(new SimpleQuote);
    auto rTS = flatRate(today, 0.05, dc);

    auto process1 = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(s1), Handle<YieldTermStructure>(flatRate(today, q1, dc)),
        Handle<YieldTermStructure>(rTS), Handle<BlackVolTermStructure>(flatVol(today, 0.2, dc)));
    auto process2 = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(s2), Handle<YieldTermStructure>(flatRate(today, 0.02, dc)),
        Handle<YieldTermStructure>(rTS), Handle<BlackVolTermStructure>(flatVol(today, 0.3, dc)));

    auto engine = ext::make_shared<AnalyticTwoAssetBarrierEngine>(process1, process2,
                                                                  Handle<Quote>(rho));
    auto europeanEngine = ext::make_shared<AnalyticEuropeanEngine>(process1);

    struct {
        Barrier::Type in, out;
        Real barrier;
    } barriers[] = {{Barrier::DownIn, Barrier::DownOut, 90.0},
                    {Barrier::UpIn, Barrier::UpOut, 110.0}};

    for (auto& b : barriers) {
        for (auto type : {Option::Call, Option::Put}) {
            for (Real strike : {90.0, 110.0}) {
                for (Rate q : {0.0, 0.04}) {
                    for (Real correlation : {-0.5, 0.5}) {
                        q1->setValue(q);
                        rho->setValue(correlation);
                        auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);

                        TwoAssetBarrierOption knockIn(b.in, b.barrier, payoff, exercise);
                        knockIn.setPricingEngine(engine);
                        TwoAssetBarrierOption knockOut(b.out, b.barrier, payoff, exercise);
                        knockOut.setPricingEngine(engine);
                        VanillaOption vanilla(payoff, exercise);
                        vanilla.setPricingEngine(europeanEngine);

                        Real calculated = knockIn.NPV() + knockOut.NPV();
                        Real expected = vanilla.NPV();
                        Real tolerance = 1.0e-10;
                        if (std::fabs(calculated - expected) > tolerance) {
                            BOOST_ERROR("in-out parity violated"
                                        << "\n    barrier type: " << b.in << "/" << b.out
                                        << "\n    option type:  " << type
                                        << "\n    strike:       " << strike
                                        << "\n    dividend:     " << q
                                        << "\n    correlation:  " << correlation
                                        << "\n    knock-in:     " << knockIn.NPV()
                                        << "\n    knock-out:    " << knockOut.NPV()
                                        << "\n    vanilla:      " << expected);
                        }
                    }
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testVolatilityOfSecondAsset) {

    BOOST_TEST_MESSAGE("Testing volatility of second asset for two-asset barrier option...");

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();
    Date exDate = today + 180;
    auto exercise = ext::make_shared<EuropeanExercise>(exDate);

    Handle<YieldTermStructure> qTS(flatRate(today, 0.01, dc));
    Handle<YieldTermStructure> rTS(flatRate(today, 0.04, dc));
    Handle<Quote> rho(ext::make_shared<SimpleQuote>(0.5));
    Handle<Quote> s2(ext::make_shared<SimpleQuote>(200.0));

    auto process1 = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)), qTS, rTS,
        Handle<BlackVolTermStructure>(flatVol(today, 0.2, dc)));

    // the volatility of the second asset depends on the strike
    std::vector<Real> strikes = {50.0, 150.0, 200.0, 250.0};
    Matrix vols(4, 1);
    vols[0][0] = 0.45;
    vols[1][0] = 0.30;
    vols[2][0] = 0.25;
    vols[3][0] = 0.22;
    auto surface = ext::make_shared<BlackVarianceSurface>(
        today, NullCalendar(), std::vector<Date>{exDate}, strikes, vols, dc);
    auto process2 = ext::make_shared<BlackScholesMertonProcess>(
        s2, qTS, rTS, Handle<BlackVolTermStructure>(surface));

    auto payoff = ext::make_shared<PlainVanillaPayoff>(Option::Call, 100.0);

    struct {
        Barrier::Type type;
        Real barrier;
    } barriers[] = {{Barrier::DownOut, 170.0},
                    {Barrier::DownIn, 170.0},
                    {Barrier::UpOut, 230.0},
                    {Barrier::UpIn, 230.0}};

    for (auto& b : barriers) {
        TwoAssetBarrierOption option(b.type, b.barrier, payoff, exercise);
        option.setPricingEngine(
            ext::make_shared<AnalyticTwoAssetBarrierEngine>(process1, process2, rho));
        Real calculated = option.NPV();

        // the second asset is only compared to the barrier
        auto flatProcess2 = ext::make_shared<BlackScholesMertonProcess>(
            s2, qTS, rTS,
            Handle<BlackVolTermStructure>(
                flatVol(today, surface->blackVol(exDate, b.barrier), dc)));
        option.setPricingEngine(
            ext::make_shared<AnalyticTwoAssetBarrierEngine>(process1, flatProcess2, rho));

        QL_CHECK_CLOSE(calculated, option.NPV(), 1e-8);
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
