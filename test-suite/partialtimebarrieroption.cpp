/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2014 Master IMAFA - Polytech'Nice Sophia - Université de Nice Sophia Antipolis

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
#include <ql/instruments/barrieroption.hpp>
#include <ql/instruments/partialtimebarrieroption.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <ql/pricingengines/barrier/analyticbarrierengine.hpp>
#include <ql/pricingengines/barrier/analyticpartialtimebarrieroptionengine.hpp>
#include <ql/pricingengines/vanilla/analyticeuropeanengine.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/volatility/equityfx/blackvariancecurve.hpp>
#include <ql/termstructures/yield/forwardcurve.hpp>
#include <ql/utilities/dataformatters.hpp>
#include <ql/time/calendars/target.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(PartialTimeBarrierOptionTests)

#undef REPORT_FAILURE
#define REPORT_FAILURE(greekName, barrierType, barrier, rebate, payoff, \
                       exercise, s, q, r, today, v, expected, calculated, \
                       error, tolerance) \
    BOOST_ERROR("\n" << barrierTypeToString(barrierType) << " " \
               << exerciseTypeToString(exercise) << " " \
               << payoff->optionType() << " option with " \
               << payoffTypeToString(payoff) << " payoff:\n" \
               << "    underlying value: " << s << "\n" \
               << "    strike:           " << payoff->strike() << "\n" \
               << "    barrier:          " << barrier << "\n" \
               << "    rebate:           " << rebate << "\n" \
               << "    dividend yield:   " << io::rate(q) << "\n" \
               << "    risk-free rate:   " << io::rate(r) << "\n" \
               << "    reference date:   " << today << "\n" \
               << "    maturity:         " << exercise->lastDate() << "\n" \
               << "    volatility:       " << io::volatility(v) << "\n\n" \
               << "    expected   " << greekName << ": " << expected << "\n" \
               << "    calculated " << greekName << ": " << calculated << "\n"\
               << "    error:            " << error << "\n" \
               << "    tolerance:        " << tolerance);

struct TestCase {
    Real underlying;
    Real strike;
    Integer days;
    Real result;
};


BOOST_AUTO_TEST_CASE(testAnalyticEngine) {
    BOOST_TEST_MESSAGE(
        "Testing analytic engine for partial-time barrier option...");

    Date today = Settings::instance().evaluationDate();

    Option::Type type = Option::Call;
    DayCounter dc = Actual360();
    Date maturity = today + 360;
    auto exercise =
        ext::make_shared<EuropeanExercise>(maturity);
    Real barrier = 100.0;
    Real rebate = 0.0;

    auto spot = ext::make_shared<SimpleQuote>();
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    auto rRate = ext::make_shared<SimpleQuote>(0.1);
    auto vol = ext::make_shared<SimpleQuote>(0.25);

    Handle<Quote> underlying(spot);
    Handle<YieldTermStructure> dividendTS(flatRate(today, qRate, dc));
    Handle<YieldTermStructure> riskFreeTS(flatRate(today, rRate, dc));
    Handle<BlackVolTermStructure> blackVolTS(flatVol(today, vol, dc));

    const auto process =
        ext::make_shared<BlackScholesMertonProcess>(underlying,
                                                      dividendTS,
                                                      riskFreeTS,
                                                      blackVolTS);
    auto engine =
        ext::make_shared<AnalyticPartialTimeBarrierOptionEngine>(process);

    TestCase cases[] = {
        {  95.0,  90.0,   1,  0.0393 },
        {  95.0, 110.0,   1,  0.0000 },
        { 105.0,  90.0,   1,  9.8751 },
        { 105.0, 110.0,   1,  6.2303 },

        {  95.0,  90.0,  90,  6.2747 },
        {  95.0, 110.0,  90,  3.7352 },
        { 105.0,  90.0,  90, 15.6324 },
        { 105.0, 110.0,  90,  9.6812 },

        {  95.0,  90.0, 180, 10.3345 },
        {  95.0, 110.0, 180,  5.8712 },
        { 105.0,  90.0, 180, 19.2896 },
        { 105.0, 110.0, 180, 11.6055 },

        {  95.0,  90.0, 270, 13.4342 },
        {  95.0, 110.0, 270,  7.1270 },
        { 105.0,  90.0, 270, 22.0753 },
        { 105.0, 110.0, 270, 12.7342 },

        {  95.0,  90.0, 359, 16.8576 },
        {  95.0, 110.0, 359,  7.5763 },
        { 105.0,  90.0, 359, 25.1488 },
        { 105.0, 110.0, 359, 13.1376 }
    };

    for (auto& i : cases) {
        Date coverEventDate = today + i.days;
        auto payoff =
            ext::make_shared<PlainVanillaPayoff>(type, i.strike);
        PartialTimeBarrierOption option(Barrier::DownOut,
                                        PartialBarrier::EndB1,
                                        barrier, rebate,
                                        coverEventDate,
                                        payoff, exercise);
        option.setPricingEngine(engine);

        spot->setValue(i.underlying);
        Real calculated = option.NPV();
        Real expected = i.result;
        Real error = std::fabs(calculated-expected);
        Real tolerance = 1e-4;
        if (error > tolerance)
            REPORT_FAILURE("value", Barrier::DownOut, barrier, rebate, payoff,
                            exercise, i.underlying, 0.0, 0.1, today, 0.25,
                            expected, calculated, error, tolerance);
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticEngineNearZeroD2) {
    BOOST_TEST_MESSAGE("Testing finiteness of partial-time barrier prices with d2 near zero...");

    Date today(1, January, 2026);
    Settings::instance().evaluationDate() = today;
    DayCounter dc = Actual365Fixed();
    const Integer pillars[] = {91, 182, 365, 730, 1095};
    const Rate rates[] = {0.01, 0.03, 0.05, 0.02, 0.04};
    const Volatility instantVols[] = {0.30, 0.22, 0.20, 0.25, 0.20};
    std::vector<Date> dates = {today}, volDates;
    std::vector<Rate> forwards = {rates[0]};
    std::vector<Rate> yields = {rates[0] - 0.5 * instantVols[0] * instantVols[0]};
    std::vector<Volatility> blackVols;
    Real variance = 0.0;
    Time previous = 0.0;
    for (Size i = 0; i < std::size(pillars); ++i) {
        Date date = today + pillars[i];
        Time t = dc.yearFraction(today, date);
        variance += instantVols[i] * instantVols[i] * (t - previous);
        previous = t;
        dates.push_back(date);
        volDates.push_back(date);
        forwards.push_back(rates[i]);
        // Carry equals half the variance rate, so d2 cancels to near zero.
        yields.push_back(rates[i] - 0.5 * instantVols[i] * instantVols[i]);
        blackVols.push_back(std::sqrt(variance / t));
    }
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)),
        Handle<YieldTermStructure>(ext::make_shared<ForwardCurve>(dates, yields, dc)),
        Handle<YieldTermStructure>(ext::make_shared<ForwardCurve>(dates, forwards, dc)),
        Handle<BlackVolTermStructure>(
            ext::make_shared<BlackVarianceCurve>(today, volDates, blackVols, dc, false)));
    auto engine = ext::make_shared<AnalyticPartialTimeBarrierOptionEngine>(process);
    auto payoff = ext::make_shared<PlainVanillaPayoff>(Option::Call, 100.0);
    auto exercise = ext::make_shared<EuropeanExercise>(today + 548);
    PartialTimeBarrierOption startOut(Barrier::DownOut, PartialBarrier::Start, 85.0, 0.0,
                                      today + 274, payoff, exercise);
    PartialTimeBarrierOption startIn(Barrier::DownIn, PartialBarrier::Start, 85.0, 0.0,
                                     today + 274, payoff, exercise);
    PartialTimeBarrierOption endOut(Barrier::DownOut, PartialBarrier::EndB1, 85.0, 0.0,
                                    today + 274, payoff, exercise);
    startOut.setPricingEngine(engine);
    startIn.setPricingEngine(engine);
    endOut.setPricingEngine(engine);
    Real outPrice = startOut.NPV(), inPrice = startIn.NPV(), endPrice = endOut.NPV();
    BOOST_CHECK(std::isfinite(outPrice));
    BOOST_CHECK(std::isfinite(inPrice));
    BOOST_CHECK(std::isfinite(endPrice));
}

BOOST_AUTO_TEST_CASE(testAnalyticEnginePutOption) {
    BOOST_TEST_MESSAGE(
        "Testing analytic engine for partial-time put barrier option...");

    Date today = Settings::instance().evaluationDate();

    Option::Type type = Option::Put;
    DayCounter dc = Actual360();
    Date maturity = today + 360;
    auto exercise =
        ext::make_shared<EuropeanExercise>(maturity);
    Real barrier = 100.0;
    Real rebate = 0.0;

    auto spot = ext::make_shared<SimpleQuote>();
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    auto rRate = ext::make_shared<SimpleQuote>(0.1);
    auto vol = ext::make_shared<SimpleQuote>(0.25);

    Handle<Quote> underlying(spot);
    Handle<YieldTermStructure> dividendTS(flatRate(today, qRate, dc));
    Handle<YieldTermStructure> riskFreeTS(flatRate(today, rRate, dc));
    Handle<BlackVolTermStructure> blackVolTS(flatVol(today, vol, dc));

    const auto process =
        ext::make_shared<BlackScholesMertonProcess>(underlying,
                                                      dividendTS,
                                                      riskFreeTS,
                                                      blackVolTS);
    auto engine =
        ext::make_shared<AnalyticPartialTimeBarrierOptionEngine>(process);

    TestCase cases[] = {
        {  95.0,  90.0,   1,  1.5551 },
        {  95.0,  95.0,   1,  2.0589 },
        {  90.0,  95.0,   1,  4.4512 },
        {  99.0,  90.0,   1,  0.3404 },

        {  95.0,  90.0,   90,  2.4181 },
        {  95.0,  95.0,   90,  3.2257 },
        {  90.0,  95.0,   90,  5.0624 },
        {  99.0,  90.0,   90,  1.5992 },

        {  95.0,  90.0,   180,  3.0021 },
        {  95.0,  95.0,   180,  4.0617 },
        {  90.0,  95.0,   180,  5.7960 },
        {  99.0,  90.0,   180,  2.1903 },

        {  95.0,  90.0,   270,  3.4194 },
        {  95.0,  95.0,   270,  4.7362 },
        {  90.0,  95.0,   270,  6.4370 },
        {  99.0,  90.0,   270,  2.6025 },

        {  95.0,  90.0,   359,  3.5965 },
        {  95.0,  95.0,   359,  5.1865 },
        {  90.0,  95.0,   359,  6.8782 },
        {  99.0,  90.0,   359,  2.7759 }
    };

    for (auto& i : cases) {
        Date coverEventDate = today + i.days;
        auto payoff =
            ext::make_shared<PlainVanillaPayoff>(type, i.strike);
        PartialTimeBarrierOption option(Barrier::UpOut,
                                        PartialBarrier::EndB1,
                                        barrier, rebate,
                                        coverEventDate,
                                        payoff, exercise);
        option.setPricingEngine(engine);

        spot->setValue(i.underlying);
        Real calculated = option.NPV();
        Real expected = i.result;
        Real error = std::fabs(calculated-expected);
        Real tolerance = 1e-4;
        if (error > tolerance)
            REPORT_FAILURE("value", Barrier::UpOut, barrier, rebate, payoff,
                            exercise, i.underlying, 0.0, 0.1, today, 0.25,
                            expected, calculated, error, tolerance);
    }
}

BOOST_AUTO_TEST_CASE(testInOutParity) {
    BOOST_TEST_MESSAGE("Testing in-out parity for partial-time barrier options...");

    Date today(1, January, 2026);
    Settings::instance().evaluationDate() = today;
    DayCounter dc = Actual365Fixed();
    auto exercise = ext::make_shared<EuropeanExercise>(today + 182);
    Date coverEventDate = today + 91;
    Real spotPrice = 100.0;
    auto spot = ext::make_shared<SimpleQuote>(spotPrice);
    Handle<Quote> underlying(spot);
    Handle<YieldTermStructure> dividendTS(flatRate(today, 0.04, dc));
    Handle<YieldTermStructure> riskFreeTS(flatRate(today, 0.08, dc));
    Handle<BlackVolTermStructure> blackVolTS(flatVol(today, 0.25, dc));
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        underlying, dividendTS, riskFreeTS, blackVolTS);
    auto barrierEngine = ext::make_shared<AnalyticPartialTimeBarrierOptionEngine>(process);
    auto vanillaEngine = ext::make_shared<AnalyticEuropeanEngine>(process);

    struct BarrierPair {
        Barrier::Type knockIn;
        Barrier::Type knockOut;
        Real barrier;
    };
    BarrierPair cases[] = {
        {Barrier::DownIn, Barrier::DownOut, 85.0},
        {Barrier::UpIn, Barrier::UpOut, 115.0}
    };

    for (auto type : {Option::Put, Option::Call}) {
        for (Real strike : {80.0, 100.0, 130.0}) {
            auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);
            VanillaOption vanilla(payoff, exercise);
            vanilla.setPricingEngine(vanillaEngine);
            Real vanillaValue = vanilla.NPV();

            for (const auto& c : cases) {
                PartialTimeBarrierOption knockIn(c.knockIn, PartialBarrier::Start,
                                                c.barrier, 0.0, coverEventDate, payoff, exercise);
                PartialTimeBarrierOption knockOut(c.knockOut, PartialBarrier::Start,
                                                 c.barrier, 0.0, coverEventDate, payoff, exercise);
                knockIn.setPricingEngine(barrierEngine);
                knockOut.setPricingEngine(barrierEngine);

                Real expected = vanillaValue - knockOut.NPV();
                Real calculated = knockIn.NPV();
                Real error = std::fabs(calculated - expected);
                Real tolerance = 1e-10;
                if (error > tolerance)
                    REPORT_FAILURE("value", c.knockIn, c.barrier, 0.0, payoff,
                                   exercise, spotPrice, 0.04, 0.08, today, 0.25,
                                   expected, calculated, error, tolerance);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testPutCallSymmetry) {
    BOOST_TEST_MESSAGE(
        "Testing put-call symmetry for the partial-time barrier option...");

    Date today = Settings::instance().evaluationDate();

    struct PutCallSymmetryTestCase {
        Real callStrike;
        Real callBarrier;
        Barrier::Type callType;
        Real putStrike;
        Real putBarrier;
        Integer days;
        Barrier::Type putType;
    };

    PutCallSymmetryTestCase cases[] = {
        { 105.2631, 95.2380, Barrier::DownOut, 95.0, 105.0, 1, Barrier::UpOut },
        { 105.2631, 95.2380, Barrier::DownOut, 95.0, 105.0, 90, Barrier::UpOut },
        { 105.2631, 95.2380, Barrier::DownOut, 95.0, 105.0, 180, Barrier::UpOut },
        { 105.2631, 95.2380, Barrier::DownOut, 95.0, 105.0, 270, Barrier::UpOut },
        { 105.2631, 95.2380, Barrier::DownOut, 95.0, 105.0, 359, Barrier::UpOut },

        { 110.0, 120.0, Barrier::UpOut, 90.9090, 83.3333, 1, Barrier::DownOut },
        { 110.0, 120.0, Barrier::UpOut, 90.9090, 83.3333, 90, Barrier::DownOut },
        { 110.0, 120.0, Barrier::UpOut, 90.9090, 83.3333, 180, Barrier::DownOut },
        { 110.0, 120.0, Barrier::UpOut, 90.9090, 83.3333, 270, Barrier::DownOut },
        { 110.0, 120.0, Barrier::UpOut, 90.9090, 83.3333, 359, Barrier::DownOut },
    };

    DayCounter dc = Actual360();
    Date maturity = today + 360;
    auto exercise =
        ext::make_shared<EuropeanExercise>(maturity);
    Real r = 0.01;
    Real rebate = 0.0;
    Real spotPrice = 100.0;

    auto spot = ext::make_shared<SimpleQuote>();
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    auto rRate = ext::make_shared<SimpleQuote>(r);
    auto vol = ext::make_shared<SimpleQuote>(0.25);

    Handle<Quote> underlying(spot);
    Handle<YieldTermStructure> dividendTSCall(flatRate(today, qRate, dc));
    Handle<YieldTermStructure> riskFreeTSCall(flatRate(today, rRate, dc));
    Handle<YieldTermStructure> dividendTSPut(flatRate(today, rRate, dc));
    Handle<YieldTermStructure> riskFreeTSPut(flatRate(today, qRate, dc));
    Handle<BlackVolTermStructure> blackVolTS(flatVol(today, vol, dc));

    const auto callProcess =
        ext::make_shared<BlackScholesMertonProcess>(underlying,
                                                      dividendTSCall,
                                                      riskFreeTSCall,
                                                      blackVolTS);
    const auto putProcess =
        ext::make_shared<BlackScholesMertonProcess>(underlying,
                                                      dividendTSPut,
                                                      riskFreeTSPut,
                                                      blackVolTS);
    auto callEngine =
        ext::make_shared<AnalyticPartialTimeBarrierOptionEngine>(callProcess);
    auto putEngine =
        ext::make_shared<AnalyticPartialTimeBarrierOptionEngine>(putProcess);

    for (auto& i : cases) {
        Date coverEventDate = today + i.days;
        auto putPayoff =
            ext::make_shared<PlainVanillaPayoff>(Option::Put, i.putStrike);
        auto callPayoff =
            ext::make_shared<PlainVanillaPayoff>(Option::Call, i.callStrike);
        PartialTimeBarrierOption putOption(i.putType,
                                        PartialBarrier::EndB1,
                                        i.putBarrier, rebate,
                                        coverEventDate,
                                        putPayoff, exercise);
        putOption.setPricingEngine(putEngine);
        PartialTimeBarrierOption callOption(i.callType,
                                        PartialBarrier::EndB1,
                                        i.callBarrier, rebate,
                                        coverEventDate,
                                        callPayoff, exercise);
        callOption.setPricingEngine(callEngine);

        spot->setValue(spotPrice);
        Real putValue = putOption.NPV();
        Real callValue = callOption.NPV();
        Real callAmount = (i.putStrike / spotPrice);
        Real error = std::fabs(putValue - callAmount * callValue);
        Real tolerance = 1e-4;
        if (error > tolerance)
            BOOST_ERROR("Failed to reproduce the put-call symmetry for the partial-time barrier options "
                        << "\n    error:      " << error);
    }
}

BOOST_AUTO_TEST_CASE(testRebate) {
    BOOST_TEST_MESSAGE("Testing rebates of partial-time barrier options...");

    Date today(1, January, 2026);
    Settings::instance().evaluationDate() = today;
    DayCounter dc = Actual365Fixed();
    Date exerciseDate = today + 365;
    Date coverEventDate = today + 182;
    auto exercise = ext::make_shared<EuropeanExercise>(exerciseDate);
    const Real rebate = 3.0;

    auto rRate = ext::make_shared<SimpleQuote>(0.05);
    auto qRate = ext::make_shared<SimpleQuote>(0.02);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)),
        Handle<YieldTermStructure>(flatRate(today, qRate, dc)),
        Handle<YieldTermStructure>(flatRate(today, rRate, dc)),
        Handle<BlackVolTermStructure>(flatVol(today, 0.25, dc)));
    auto partialEngine = ext::make_shared<AnalyticPartialTimeBarrierOptionEngine>(process);
    auto barrierEngine = ext::make_shared<AnalyticBarrierEngine>(process);

    struct Case {
        Barrier::Type type;
        Real barrier;
    };
    Case cases[] = {{Barrier::DownOut, 85.0},
                    {Barrier::UpOut, 115.0},
                    {Barrier::DownIn, 85.0},
                    {Barrier::UpIn, 115.0}};

    auto partialRebate = [&](Barrier::Type type, Real barrier,
                             const ext::shared_ptr<PlainVanillaPayoff>& payoff) {
        PartialTimeBarrierOption withRebate(type, PartialBarrier::Start, barrier, rebate,
                                            coverEventDate, payoff, exercise);
        PartialTimeBarrierOption withoutRebate(type, PartialBarrier::Start, barrier, 0.0,
                                               coverEventDate, payoff, exercise);
        withRebate.setPricingEngine(partialEngine);
        withoutRebate.setPricingEngine(partialEngine);
        return withRebate.NPV() - withoutRebate.NPV();
    };

    // The barrier is only monitored until the cover event, so the rebate
    // is the one of a standard barrier option expiring at the cover event:
    // the same for knock-outs (paid at the hit), and discounted from the
    // cover event to the exercise date for knock-ins (paid at expiry).
    Real coverToExpiry = process->riskFreeRate()->discount(exerciseDate) /
                         process->riskFreeRate()->discount(coverEventDate);
    for (auto optionType : {Option::Call, Option::Put}) {
        auto payoff = ext::make_shared<PlainVanillaPayoff>(optionType, 100.0);
        for (const auto& c : cases) {
            Real calculated = partialRebate(c.type, c.barrier, payoff);

            auto coverEventExercise = ext::make_shared<EuropeanExercise>(coverEventDate);
            BarrierOption withRebate(c.type, c.barrier, rebate, payoff, coverEventExercise);
            BarrierOption withoutRebate(c.type, c.barrier, 0.0, payoff, coverEventExercise);
            withRebate.setPricingEngine(barrierEngine);
            withoutRebate.setPricingEngine(barrierEngine);
            Real expected = withRebate.NPV() - withoutRebate.NPV();
            if (c.type == Barrier::DownIn || c.type == Barrier::UpIn)
                expected *= coverToExpiry;

            if (std::fabs(calculated - expected) > 1.0e-10)
                BOOST_ERROR("failed to reproduce rebate value:"
                            << "\n    option type:  " << optionType
                            << "\n    barrier type: " << c.type
                            << "\n    calculated:   " << calculated
                            << "\n    expected:     " << expected);
        }
    }

    // with zero rates exactly one rebate is paid on every path
    rRate->setValue(0.0);
    qRate->setValue(0.0);
    auto call = ext::make_shared<PlainVanillaPayoff>(Option::Call, 100.0);
    for (Real barrier : {85.0, 115.0}) {
        Barrier::Type in = barrier < 100.0 ? Barrier::DownIn : Barrier::UpIn;
        Barrier::Type out = barrier < 100.0 ? Barrier::DownOut : Barrier::UpOut;
        Real total = partialRebate(in, barrier, call) + partialRebate(out, barrier, call);
        QL_CHECK_SMALL(total - rebate, 1.0e-10);
    }

    // end options don't support rebates yet; they must not be ignored
    PartialTimeBarrierOption endOption(Barrier::DownOut, PartialBarrier::EndB1, 85.0, rebate,
                                       coverEventDate, call, exercise);
    endOption.setPricingEngine(partialEngine);
    BOOST_CHECK_EXCEPTION(endOption.NPV(), Error,
        ExpectedErrorMessage("rebates are only supported for barriers monitored from the start"));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
