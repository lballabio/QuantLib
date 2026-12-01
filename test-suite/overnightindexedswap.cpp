/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2009 Roland Lichters
 Copyright (C) 2014 Peter Caspers
 Copyright (C) 2026 Sergio Araujo
 Copyright (C) 2026 Kyrylo Protsenko
 Copyright (C) 2026 Thiago Rodrigues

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

#include <ql/termstructures/yield/oisratehelper.hpp>
#include <ql/instruments/makeois.hpp>
#include <ql/instruments/nonstandardswap.hpp>
#include <ql/pricingengines/swap/discountingswapengine.hpp>
#include <ql/termstructures/yield/piecewiseyieldcurve.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/calendars/target.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/thirty360.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <ql/time/daycounters/simpledaycounter.hpp>
#include <ql/time/schedule.hpp>
#include <ql/indexes/ibor/estr.hpp>
#include <ql/indexes/ibor/euribor.hpp>
#include <ql/indexes/ibor/fedfunds.hpp>
#include <ql/indexes/ibor/sofr.hpp>
#include <ql/cashflows/iborcoupon.hpp>
#include <ql/cashflows/cashflowvectors.hpp>
#include <ql/cashflows/cashflows.hpp>
#include <ql/cashflows/couponpricer.hpp>
#include <ql/cashflows/overnightindexedcouponpricer.hpp>
#include <ql/cashflows/overnightindexedcoupon.hpp>
#include <ql/math/rounding.hpp>
#include <ql/currencies/europe.hpp>
#include <ql/time/calendars/unitedstates.hpp>
#include <ql/time/calendars/jointcalendar.hpp>
#include <ql/utilities/dataformatters.hpp>
#include <ql/indexes/ibor/sonia.hpp>
#include <ql/indexes/ibor/eonia.hpp>
#include <ql/indexes/ibor/corra.hpp>
#include <ql/indexes/ibor/tibor.hpp>
#include <ql/indexes/ibor/aonia.hpp>
#include <ql/indexes/ibor/tonar.hpp>
#include <ql/indexes/ibor/saron.hpp>
#include <ql/indexes/ibor/nzocr.hpp>
#include <ql/indexes/ibor/destr.hpp>
#include <ql/indexes/ibor/swestr.hpp>
#include <ql/indexes/ibor/kofr.hpp>
#include <ql/indexes/ibor/mosprime.hpp>
#include <ql/indexes/ibor/cdi.hpp>
#include <ql/time/calendars/brazil.hpp>
#include <ql/time/daycounters/business252.hpp>

#include <iostream>
#include <iomanip>

using namespace QuantLib;
using namespace boost::unit_test_framework;

using std::exp;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(OvernightIndexedSwapTests)

struct Datum {
    Integer settlementDays;
    Integer n;
    TimeUnit unit;
    Rate rate;
};

Datum depositData[] = {
    { 0, 1, Days, 1.10 },
    { 1, 1, Days, 1.10 },
    { 2, 1, Weeks, 1.40 },
    { 2, 2, Weeks, 1.50 },
    { 2, 1, Months, 1.70 },
    { 2, 2, Months, 1.90 },
    { 2, 3, Months, 2.05 },
    { 2, 4, Months, 2.08 },
    { 2, 5, Months, 2.11 },
    { 2, 6, Months, 2.13 }
};

Datum estrSwapData[] = {
    { 2,  1, Weeks, 1.245 },
    { 2,  2, Weeks, 1.269 },
    { 2,  3, Weeks, 1.277 },
    { 2,  1, Months, 1.281 },
    { 2,  2, Months, 1.18 },
    { 2,  3, Months, 1.143 },
    { 2,  4, Months, 1.125 },
    { 2,  5, Months, 1.116 },
    { 2,  6, Months, 1.111 },
    { 2,  7, Months, 1.109 },
    { 2,  8, Months, 1.111 },
    { 2,  9, Months, 1.117 },
    { 2, 10, Months, 1.129 },
    { 2, 11, Months, 1.141 },
    { 2, 12, Months, 1.153 },
    { 2, 15, Months, 1.218 },
    { 2, 18, Months, 1.308 },
    { 2, 21, Months, 1.407 },
    { 2,  2,  Years, 1.510 },
    { 2,  3,  Years, 1.916 },
    { 2,  4,  Years, 2.254 },
    { 2,  5,  Years, 2.523 },
    { 2,  6,  Years, 2.746 },
    { 2,  7,  Years, 2.934 },
    { 2,  8,  Years, 3.092 },
    { 2,  9,  Years, 3.231 },
    { 2, 10,  Years, 3.380 },
    { 2, 11,  Years, 3.457 },
    { 2, 12,  Years, 3.544 },
    { 2, 15,  Years, 3.702 },
    { 2, 20,  Years, 3.703 },
    { 2, 25,  Years, 3.541 },
    { 2, 30,  Years, 3.369 }
};

struct CommonVars {
    // global data
    Date today, settlement;
    Swap::Type type;
    Real nominal;
    Calendar calendar;
    Natural settlementDays;

    Period fixedEstrPeriod, floatingEstrPeriod;
    DayCounter fixedEstrDayCount;
    BusinessDayConvention fixedEstrConvention, floatingEstrConvention;
    ext::shared_ptr<Estr> estrIndex;
    RelinkableHandle<YieldTermStructure> estrTermStructure;

    Frequency fixedSwapFrequency;
    DayCounter fixedSwapDayCount;
    BusinessDayConvention fixedSwapConvention;
    ext::shared_ptr<IborIndex> swapIndex;
    RelinkableHandle<YieldTermStructure> swapTermStructure;

    // utilities
    ext::shared_ptr<OvernightIndexedSwap>
    makeSwap(Period length,
             Rate fixedRate,
             Spread spread,
             bool telescopicValueDates,
             Date effectiveDate = Date(),
             Integer paymentLag = 0,
             RateAveraging::Type averagingMethod = RateAveraging::Compound,
             const std::optional<Integer>& roundingPrecision = std::nullopt) {
        return MakeOIS(length, estrIndex)
            .withFixedRate(fixedRate)
            .withEffectiveDate(effectiveDate == Date() ? settlement : effectiveDate)
            .withOvernightLegSpread(spread)
            .withNominal(nominal)
            .withPaymentLag(paymentLag)
            .withDiscountingTermStructure(estrTermStructure)
            .withTelescopicValueDates(telescopicValueDates)
            .withAveragingMethod(averagingMethod)
            .withRoundingPrecision(roundingPrecision);
    }

    ext::shared_ptr<OvernightIndexedSwap>
    makeSwapWithLookback(Period length,
                         Rate fixedRate,
                         Integer paymentLag,
                         Natural lookbackDays,
                         Natural lockoutDays,
                         bool applyObservationShift,
                         bool telescopicValueDates) {
        return MakeOIS(length, estrIndex)
            .withFixedRate(fixedRate)
            .withEffectiveDate(settlement)
            .withNominal(nominal)
            .withPaymentLag(paymentLag)
            .withDiscountingTermStructure(estrTermStructure)
            .withLookbackDays(lookbackDays)
            .withLockoutDays(lockoutDays)
            .withObservationShift(applyObservationShift)
            .withTelescopicValueDates(telescopicValueDates);
    }

    CommonVars() {
        type = Swap::Payer;
        settlementDays = 2;
        nominal = 100.0;
        fixedEstrConvention = ModifiedFollowing;
        floatingEstrConvention = ModifiedFollowing;
        fixedEstrPeriod = 1*Years;
        floatingEstrPeriod = 1*Years;
        fixedEstrDayCount = Actual360();
        estrIndex = ext::make_shared<Estr>(estrTermStructure);
        fixedSwapConvention = ModifiedFollowing;
        fixedSwapFrequency = Annual;
        fixedSwapDayCount = Thirty360(Thirty360::BondBasis);
        swapIndex = ext::make_shared<Euribor3M>(swapTermStructure);
        calendar = estrIndex->fixingCalendar();
        today = Date(5, February, 2009);
        Settings::instance().evaluationDate() = today;
        settlement = calendar.advance(today,settlementDays*Days,Following);
        estrTermStructure.linkTo(flatRate(today, 0.05, Actual365Fixed()));
    }
};

void testBootstrap(bool telescopicValueDates,
                   RateAveraging::Type averagingMethod,
                   Real tolerance = 1.0e-8) {

    CommonVars vars;

    Natural paymentLag = 2;

    std::vector<ext::shared_ptr<RateHelper> > estrHelpers;
    auto spread = makeQuoteHandle(0.0);

    auto euribor3m = ext::make_shared<Euribor3M>();
    auto estr = ext::make_shared<Estr>();

    for (auto& i : depositData) {
        Real rate = 0.01 * i.rate;
        auto simple = ext::make_shared<SimpleQuote>(rate);
        ext::shared_ptr<Quote> quote (simple);
        Period term = i.n * i.unit;
        auto helper = ext::make_shared<DepositRateHelper>(
                Handle<Quote>(quote), term, i.settlementDays, euribor3m->fixingCalendar(),
                euribor3m->businessDayConvention(), euribor3m->endOfMonth(), euribor3m->dayCounter());

        if (term <= 2*Days)
            estrHelpers.push_back(helper);
    }

    for (auto& i : estrSwapData) {
        Real rate = 0.01 * i.rate;
        auto simple = ext::make_shared<SimpleQuote>(rate);
        ext::shared_ptr<Quote> quote (simple);
        Period term = i.n * i.unit;
        auto helper = ext::make_shared<OISRateHelper>(i.settlementDays,
                                                      term,
                                                      Handle<Quote>(quote),
                                                      estr,
                                                      Handle<YieldTermStructure>(),
                                                      telescopicValueDates,
                                                      paymentLag,
                                                      Following,
                                                      Annual,
                                                      Calendar(),
                                                      0 * Days,
                                                      spread,
                                                      Pillar::LastRelevantDate,
                                                      Date(),
                                                      averagingMethod);
        estrHelpers.push_back(helper);
    }

    auto estrTS = ext::make_shared<PiecewiseYieldCurve<Discount, LogLinear>>(vars.today, estrHelpers, Actual365Fixed());

    vars.estrTermStructure.linkTo(estrTS);

    // test curve consistency
    for (auto& i : estrSwapData) {
        Rate expected = i.rate / 100;
        Period term = i.n * i.unit;
        // test telescopic value dates (in bootstrap) against non telescopic value dates (swap here)
        ext::shared_ptr<OvernightIndexedSwap> swap =
            vars.makeSwap(term, 0.0, 0.0, false, Date(), paymentLag, averagingMethod);
        Rate calculated = swap->fairRate();
        Rate error = std::fabs(expected-calculated);

        if (error>tolerance)
            BOOST_ERROR("curve inconsistency:" << std::setprecision(10) <<
                        "\n swap length:     " << term <<
                        "\n quoted rate:     " << expected <<
                        "\n calculated rate: " << calculated <<
                        "\n error:           " << error <<
                        "\n tolerance:       " << tolerance);
    }
}


BOOST_AUTO_TEST_CASE(testFairRate) {

    BOOST_TEST_MESSAGE("Testing Estr-swap calculation of fair fixed rate...");

    CommonVars vars;

    Period lengths[] = { 1*Years, 2*Years, 5*Years, 10*Years, 20*Years };
    Spread spreads[] = { -0.001, -0.01, 0.0, 0.01, 0.001 };

    for (auto& length : lengths) {
        for (Real spread : spreads) {

            ext::shared_ptr<OvernightIndexedSwap> swap = vars.makeSwap(length, 0.0, spread, false);
            ext::shared_ptr<OvernightIndexedSwap> swap2 = vars.makeSwap(length, 0.0, spread, true);
            if(std::fabs(swap->fairRate()-swap2->fairRate()) > 1.0e-10) {
                BOOST_ERROR("fair rates are different:\n"
                            << std::setprecision(2) << "    length: " << length << " \n"
                            << "    floating spread: " << io::rate(spread) << "\n"
                            << std::setprecision(12)
                            << "    fair rate (non telescopic value dates): " << swap->fairRate()
                            << "\n"
                            << "    fair rate (telescopic value dates)    : " << swap2->fairRate());
            }
            swap = vars.makeSwap(length, swap->fairRate(), spread, false);
            if (std::fabs(swap->NPV()) > 1.0e-10) {
                BOOST_ERROR("recalculating with implied rate (non telescopic value dates):\n"
                            << std::setprecision(2) << "    length: " << length << " \n"
                            << "    floating spread: " << io::rate(spread) << "\n"
                            << "    swap value: " << swap->NPV());
            }
            swap = vars.makeSwap(length, swap->fairRate(), spread, true);
            if (std::fabs(swap->NPV()) > 1.0e-10) {
                BOOST_ERROR("recalculating with implied rate (telescopic value dates):\n"
                            << std::setprecision(2) << "    length: " << length << " \n"
                            << "    floating spread: " << io::rate(spread) << "\n"
                            << "    swap value: " << swap->NPV());
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testFairSpread) {

    BOOST_TEST_MESSAGE("Testing Estr-swap calculation of fair floating spread...");

    CommonVars vars;

    Period lengths[] = { 1*Years, 2*Years, 5*Years, 10*Years, 20*Years };
    Rate rates[] = { 0.04, 0.05, 0.06, 0.07 };

    for (auto& length : lengths) {
        for (Real j : rates) {

            ext::shared_ptr<OvernightIndexedSwap> swap = vars.makeSwap(length, j, 0.0, false);
            ext::shared_ptr<OvernightIndexedSwap> swap2 = vars.makeSwap(length, j, 0.0, true);
            Spread fairSpread = swap->fairSpread();
            Spread fairSpread2 = swap2->fairSpread();
            if(std::fabs(fairSpread-fairSpread2) > 1.0e-10) {
                BOOST_ERROR(
                    "fair spreads are different:\n"
                    << std::setprecision(2) << "\n     length: " << length
                    << "\n fixed rate: " << io::rate(j)
                    << "\nfair spread (non telescopic value dates): " << io::rate(fairSpread)
                    << "\nfair spread (telescopic value dates)    : " << io::rate(fairSpread2));
            }
            swap = vars.makeSwap(length, j, fairSpread, false);
            if (std::fabs(swap->NPV()) > 1.0e-10) {
                BOOST_ERROR("\nrecalculating with implied spread (non telescopic value dates):"
                            << std::setprecision(2) << "\n     length: " << length
                            << "\n fixed rate: " << io::rate(j) << "\nfair spread: "
                            << io::rate(fairSpread) << "\n swap value: " << swap->NPV());
            }
            swap = vars.makeSwap(length, j, fairSpread, true);
            if (std::fabs(swap->NPV()) > 1.0e-10) {
                BOOST_ERROR("\nrecalculating with implied spread (telescopic value dates):"
                            << std::setprecision(2) << "\n     length: " << length
                            << "\n fixed rate: " << io::rate(j) << "\nfair spread: "
                            << io::rate(fairSpread) << "\n swap value: " << swap->NPV());
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testCachedValue) {

    BOOST_TEST_MESSAGE("Testing Estr-swap calculation against cached value...");

    CommonVars vars;

    Settings::instance().evaluationDate() = vars.today;
    vars.settlement =
        vars.calendar.advance(vars.today,vars.settlementDays,Days);
    Real flat = 0.05;
    vars.estrTermStructure.linkTo(flatRate(vars.settlement,flat,Actual360()));
    Real fixedRate = exp(flat) - 1;
    ext::shared_ptr<OvernightIndexedSwap> swap = vars.makeSwap(1*Years, fixedRate, 0.0,false);
    ext::shared_ptr<OvernightIndexedSwap> swap2 = vars.makeSwap(1*Years, fixedRate, 0.0,true);
    Real cachedNPV   = 0.001730450147;
    Real tolerance = 1.0e-11;
    if (std::fabs(swap->NPV()-cachedNPV) > tolerance)
        BOOST_ERROR("\nfailed to reproduce cached swap value (non telescopic value dates):" <<
                    std::fixed << std::setprecision(12) <<
                    "\ncalculated: " << swap->NPV() <<
                    "\n  expected: " << cachedNPV <<
                    "\n tolerance:" << tolerance);
    if (std::fabs(swap2->NPV()-cachedNPV) > tolerance)
        BOOST_ERROR("\nfailed to reproduce cached swap value (telescopic value dates):" <<
                    std::fixed << std::setprecision(12) <<
                    "\ncalculated: " << swap->NPV() <<
                    "\n  expected: " << cachedNPV <<
                    "\n tolerance:" << tolerance);
}

BOOST_AUTO_TEST_CASE(testBaseBootstrap) {
    BOOST_TEST_MESSAGE("Testing Estr-swap curve building with daily compounded ON rates...");
    testBootstrap(false, RateAveraging::Compound);
}

BOOST_AUTO_TEST_CASE(testBootstrapWithArithmeticAverage) {
    BOOST_TEST_MESSAGE("Testing Estr-swap curve building with arithmetic average ON rates...");
    testBootstrap(false, RateAveraging::Simple);
}

BOOST_AUTO_TEST_CASE(testBootstrapWithTelescopicDates) {
    BOOST_TEST_MESSAGE(
        "Testing Estr-swap curve building with telescopic value dates and DCON rates...");
    testBootstrap(true, RateAveraging::Compound);
}

BOOST_AUTO_TEST_CASE(testBootstrapWithTelescopicDatesAndArithmeticAverage) {
    BOOST_TEST_MESSAGE(
        "Testing Estr-swap curve building with telescopic value dates and AAON rates...");
    // Given that we are using an approximation that omits
    // the required convexity correction, a lower tolerance
    // is needed.
    testBootstrap(true, RateAveraging::Simple, 1.0e-5);
}

BOOST_AUTO_TEST_CASE(testBootstrapWithCustomPricer) {
    BOOST_TEST_MESSAGE("Testing Estr-swap curve building with custom pricer...");

    CommonVars vars;

    Natural paymentLag = 2;
    bool telescopicValueDates = false;
    auto averagingMethod = RateAveraging::Simple;
    auto pricer =
        ext::make_shared<ArithmeticAveragedOvernightIndexedCouponPricer>(0.02, 0.15, true);

    std::vector<ext::shared_ptr<RateHelper> > estrHelpers;
    auto spread = makeQuoteHandle(0.0);

    auto euribor3m = ext::make_shared<Euribor3M>();
    auto estr = ext::make_shared<Estr>();

    for (auto& i : estrSwapData) {
        Real rate = 0.01 * i.rate;
        auto simple = ext::make_shared<SimpleQuote>(rate);
        ext::shared_ptr<Quote> quote (simple);
        Period term = i.n * i.unit;
        auto helper = ext::make_shared<OISRateHelper>(i.settlementDays,
                                                      term,
                                                      Handle<Quote>(quote),
                                                      estr,
                                                      Handle<YieldTermStructure>(),
                                                      telescopicValueDates,
                                                      paymentLag,
                                                      Following,
                                                      Annual,
                                                      Calendar(),
                                                      0 * Days,
                                                      spread,
                                                      Pillar::LastRelevantDate,
                                                      Date(),
                                                      averagingMethod,
                                                      std::nullopt,
                                                      std::nullopt,
                                                      Calendar(),
                                                      Null<Natural>(),
                                                      0,
                                                      false,
                                                      pricer);
        estrHelpers.push_back(helper);
    }

    auto estrTS = ext::make_shared<PiecewiseYieldCurve<Discount, LogLinear>>(vars.today, estrHelpers, Actual365Fixed());

    vars.estrTermStructure.linkTo(estrTS);

    // test curve consistency
    for (auto& i : estrSwapData) {
        Rate expected = i.rate / 100;
        Period term = i.n * i.unit;

        ext::shared_ptr<OvernightIndexedSwap> swap =
            vars.makeSwap(term, 0.0, 0.0, false, Date(), paymentLag, averagingMethod);
        setCouponPricer(swap->overnightLeg(), pricer);

        Rate calculated = swap->fairRate();
        Rate error = std::fabs(expected-calculated);
        Real tolerance = 1.0e-8;

        if (error>tolerance)
            BOOST_ERROR("curve inconsistency:" << std::setprecision(10) <<
                        "\n swap length:     " << term <<
                        "\n quoted rate:     " << expected <<
                        "\n calculated rate: " << calculated <<
                        "\n error:           " << error <<
                        "\n tolerance:       " << tolerance);
    }
}


void testBootstrapWithLookback(Natural lookbackDays,
                               Natural lockoutDays,
                               bool applyObservationShift,
                               bool telescopicValueDates,
                               Natural paymentLag) {

    CommonVars vars;

    std::vector<ext::shared_ptr<RateHelper> > estrHelpers;

    auto estr = ext::make_shared<Estr>();
    auto spread = makeQuoteHandle(0.0);


    for (auto& i : estrSwapData) {
        Real rate = 0.01 * i.rate;
        auto quote = ext::make_shared<SimpleQuote>(rate);
        Period term = i.n * i.unit;
        auto helper = ext::make_shared<OISRateHelper>(i.settlementDays,
                                                      term,
                                                      Handle<Quote>(quote),
                                                      estr,
                                                      Handle<YieldTermStructure>(),
                                                      telescopicValueDates,
                                                      paymentLag,
                                                      Following,
                                                      Annual,
                                                      Calendar(),
                                                      0 * Days,
                                                      spread,
                                                      Pillar::LastRelevantDate,
                                                      Date(),
                                                      RateAveraging::Compound,
                                                      std::nullopt,
                                                      std::nullopt,
                                                      Calendar(),
                                                      lookbackDays,
                                                      lockoutDays,
                                                      applyObservationShift);
        estrHelpers.push_back(helper);
    }

    auto estrTS = ext::make_shared<PiecewiseYieldCurve<ForwardRate, BackwardFlat>>(vars.today, estrHelpers, Actual365Fixed());

    vars.estrTermStructure.linkTo(estrTS);

    // test curve consistency
    for (auto& i : estrSwapData) {
        Rate expected = i.rate / 100;
        Period term = i.n * i.unit;
        ext::shared_ptr<OvernightIndexedSwap> swap =
            vars.makeSwapWithLookback(term, 0.0, paymentLag, lookbackDays, lockoutDays,
                                      applyObservationShift, telescopicValueDates);
        Rate calculated = swap->fairRate();
        Rate error = std::fabs(expected-calculated);
        Real tolerance = 1e-8;

        if (error>tolerance)
            BOOST_ERROR("curve inconsistency:" << std::setprecision(10) <<
                        "\n swap length:     " << term <<
                        "\n quoted rate:     " << expected <<
                        "\n calculated rate: " << calculated <<
                        "\n error:           " << error <<
                        "\n tolerance:       " << tolerance);
    }
}



BOOST_AUTO_TEST_CASE(testBootstrapWithLookbackDays) {
    BOOST_TEST_MESSAGE("Testing Estr-swap curve building with lookback days...");

    auto lookbackDays = 2;
    auto lockoutDays = 0;
    auto applyObservationShift = false;
    auto paymentLag = 2;

    testBootstrapWithLookback(lookbackDays, lockoutDays, applyObservationShift, false, paymentLag);

    BOOST_CHECK_EXCEPTION(
        testBootstrapWithLookback(lookbackDays, lockoutDays, applyObservationShift, true, paymentLag),
        Error, ExpectedErrorMessage("Telescopic formula cannot be applied"));
}

BOOST_AUTO_TEST_CASE(testBootstrapWithLookbackDaysAndShift) {
    BOOST_TEST_MESSAGE("Testing Estr-swap curve building with lookback days and observation shift...");

    auto lookbackDays = 2;
    auto lockoutDays = 0;
    auto applyObservationShift = true;
    auto paymentLag = 2;

    testBootstrapWithLookback(lookbackDays, lockoutDays, applyObservationShift, false, paymentLag);

    testBootstrapWithLookback(lookbackDays, lockoutDays, applyObservationShift, true, paymentLag);
}

BOOST_AUTO_TEST_CASE(testBootstrapWithLockoutDays) {
    BOOST_TEST_MESSAGE("Testing Estr-swap curve building with lookback and lockout days...");

    auto lookbackDays = 2;
    auto lockoutDays = 2;
    auto applyObservationShift = false;
    auto paymentLag = 0;

    testBootstrapWithLookback(lookbackDays, lockoutDays, applyObservationShift, false, paymentLag);

    BOOST_CHECK_EXCEPTION(
        testBootstrapWithLookback(lookbackDays, lockoutDays, applyObservationShift, true, paymentLag),
        Error, ExpectedErrorMessage("Telescopic formula cannot be applied"));
}

BOOST_AUTO_TEST_CASE(testBootstrapWithLockoutDaysAndShift) {
    BOOST_TEST_MESSAGE("Testing Estr-swap curve building with lookback and lockout days and observation shift...");

    auto lookbackDays = 2;
    auto lockoutDays = 2;
    auto applyObservationShift = true;
    auto paymentLag = 0;

    testBootstrapWithLookback(lookbackDays, lockoutDays, applyObservationShift, false, paymentLag);

    testBootstrapWithLookback(lookbackDays, lockoutDays, applyObservationShift, true, paymentLag);
}


BOOST_AUTO_TEST_CASE(testSeasonedSwaps) {

    BOOST_TEST_MESSAGE("Testing seasoned Estr-swap calculation...");

    CommonVars vars;

    Period lengths[] = { 1*Years, 2*Years, 5*Years, 10*Years, 20*Years };
    Spread spreads[] = { -0.001, -0.01, 0.0, 0.01, 0.001 };

    Date effectiveDate = Date(2, February, 2009);

    vars.estrIndex->addFixing(Date(2,February,2009), 0.0010); // fake fixing values
    vars.estrIndex->addFixing(Date(3,February,2009), 0.0011);
    vars.estrIndex->addFixing(Date(4,February,2009), 0.0012);
    vars.estrIndex->addFixing(Date(5,February,2009), 0.0013);

    for (auto& length : lengths) {
        for (Real spread : spreads) {

            ext::shared_ptr<OvernightIndexedSwap> swap =
                vars.makeSwap(length, 0.0, spread, false, effectiveDate);
            ext::shared_ptr<OvernightIndexedSwap> swap2 =
                vars.makeSwap(length, 0.0, spread, true, effectiveDate);
            if (std::fabs(swap->NPV() - swap2->NPV()) > 1.0e-10) {
                BOOST_ERROR("swap npv is different:\n"
                            << std::setprecision(2) << "    length: " << length << " \n"
                            << "    floating spread: " << io::rate(spread) << "\n"
                            << "    swap value (non telescopic value dates): " << swap->NPV()
                            << "\n    swap value (telescopic value dates    ): " << swap2->NPV());
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testBootstrapRegression) {
    BOOST_TEST_MESSAGE("Testing 1.16 regression with OIS bootstrap...");

    Datum data[] = {
        { 0,  1, Days,   0.0066   },
        { 2,  1, Weeks,  0.006445 },
        { 2,  2, Weeks,  0.006455 },
        { 2,  3, Weeks,  0.00645  },
        { 2,  1, Months, 0.00675  },
        { 2,  2, Months, 0.007    },
        { 2,  3, Months, 0.00724  },
        { 2,  4, Months, 0.007533 },
        { 2,  5, Months, 0.00785  },
        { 2,  6, Months, 0.00814  },
        { 2,  9, Months, 0.00889  },
        { 2,  1, Years,  0.00967  },
        { 2,  2, Years,  0.01221  },
        { 2,  3, Years,  0.01413  },
        { 2,  4, Years,  0.01555  },
        { 2,  5, Years,  0.01672  },
        { 2, 10, Years,  0.02005  },
        { 2, 12, Years,  0.0208   },
        { 2, 15, Years,  0.02152  },
        { 2, 20, Years,  0.02215  },
        { 2, 25, Years,  0.02233  },
        { 2, 30, Years,  0.02234  },
        { 2, 40, Years,  0.02233  }
    };

    Settings::instance().evaluationDate() = Date(21, February, 2017);

    std::vector<ext::shared_ptr<RateHelper> > helpers;
    auto index = ext::make_shared<FedFunds>();
    Spread spread = 0.0;

    helpers.push_back(
        ext::make_shared<DepositRateHelper>(data[0].rate,
                                            Period(data[0].n, data[0].unit),
                                            index->fixingDays(),
                                            index->fixingCalendar(),
                                            index->businessDayConvention(),
                                            index->endOfMonth(),
                                            index->dayCounter()));

    for (Size i=1; i<std::size(data); ++i) {
        helpers.push_back(
            ext::make_shared<OISRateHelper>(
                                  data[i].settlementDays,
                                  Period(data[i].n, data[i].unit),
                                  Handle<Quote>(ext::make_shared<SimpleQuote>(data[i].rate)),
                                  index,
                                  Handle<YieldTermStructure>(),
                                  false, 2,
                                  Following, Annual, Calendar(), 0*Days, spread,
                                  // this bootstrap fails with the default LastRelevantDate choice
                                  Pillar::MaturityDate));
    }

    PiecewiseYieldCurve<Discount,LogCubic> curve(0, UnitedStates(UnitedStates::GovernmentBond),
                                                 helpers, Actual365Fixed(), MonotonicLogCubic());

    BOOST_CHECK_NO_THROW(curve.discount(1.0));
}

BOOST_AUTO_TEST_CASE(test131BootstrapRegression) {
    BOOST_TEST_MESSAGE("Testing 1.31 regression with OIS bootstrap...");

    Date today(11, December, 2012);
    Settings::instance().evaluationDate() = today;

    auto estr = ext::make_shared<Estr>();

    std::vector<ext::shared_ptr<RateHelper>> helpers;
    helpers.push_back(ext::make_shared<OISRateHelper>(2, 1 * Weeks, makeQuoteHandle(0.070/100), estr));
    helpers.push_back(ext::make_shared<OISRateHelper>(Date(16, January, 2013), Date(13, February, 2013), makeQuoteHandle(0.046/100), estr));

    auto curve = PiecewiseYieldCurve<ForwardRate,BackwardFlat>(0, TARGET(), helpers, Actual365Fixed());
    BOOST_CHECK_NO_THROW(curve.nodes());
}

BOOST_AUTO_TEST_CASE(testBootstrapWithDifferentCalendars) {
    BOOST_TEST_MESSAGE("Testing OIS bootstrap when the swap maturity is not a fixing day for the index...");

    Date today(10, April, 2025);
    Settings::instance().evaluationDate() = today;

    Datum data[] = {
        { 2,  1, Years,  0.037755 },
        { 2,  2, Years,  0.034115 },
        { 2,  3, Years,  0.033417 }
    };

    std::vector<ext::shared_ptr<RateHelper> > helpers;
    auto index = ext::make_shared<Sofr>();

    auto calendar = UnitedStates(UnitedStates::FederalReserve);

    helpers.reserve(std::size(data));
for (auto & i : data) {
        helpers.push_back(
            ext::make_shared<OISRateHelper>(
                                  i.settlementDays,
                                  Period(i.n, i.unit),
                                  makeQuoteHandle(i.rate),
                                  index,
                                  Handle<YieldTermStructure>(),
                                  false, 0,
                                  Following, Annual, calendar, 0*Days, 0.0,
                                  Pillar::LastRelevantDate, Date(),
                                  RateAveraging::Compound, std::nullopt, std::nullopt,
                                  calendar, Null<Natural>(), 0, false,
                                  ext::shared_ptr<FloatingRateCouponPricer>(),
                                  DateGeneration::Backward, calendar));
    }

    BOOST_CHECK_EQUAL(helpers.back()->maturityDate(), Date(14, April, 2028)); // Good Friday; holiday for SOFR
                                                                              // but not for Federal Reserve
    BOOST_CHECK_EQUAL(helpers.back()->latestRelevantDate(), Date(17, April, 2028)); // end of last fixing

    auto curve = PiecewiseYieldCurve<ForwardRate,BackwardFlat>(today, helpers, Actual365Fixed());
    BOOST_CHECK_NO_THROW(curve.nodes());
}

BOOST_AUTO_TEST_CASE(testConstructorsAndNominals) {
    BOOST_TEST_MESSAGE("Testing different constructors for OIS...");

    CommonVars vars;

    Date spot = vars.calendar.advance(vars.today, 2*Days);
    Real nominal = 100000.0;

    // constant notional, same schedule

    Schedule schedule = MakeSchedule()
        .from(spot)
        .to(vars.calendar.advance(spot, 2*Years))
        .withCalendar(vars.calendar)
        .withFrequency(Annual);

    auto ois_1 = OvernightIndexedSwap(Swap::Payer,
                                      nominal,
                                      schedule,
                                      0.03,
                                      Actual360(),
                                      vars.estrIndex);

    BOOST_CHECK_EQUAL(ois_1.fixedSchedule().tenor(), 1*Years);
    BOOST_CHECK_EQUAL(ois_1.overnightSchedule().tenor(), 1*Years);
    BOOST_CHECK_EQUAL(ois_1.paymentFrequency(), Annual);

    BOOST_CHECK_EQUAL(ois_1.nominal(), nominal);

    BOOST_CHECK_EQUAL(ois_1.nominals().size(), Size(1));
    BOOST_CHECK_EQUAL(ois_1.nominals()[0], nominal);

    BOOST_CHECK_EQUAL(ois_1.fixedNominals().size(), Size(1));
    BOOST_CHECK_EQUAL(ois_1.fixedNominals()[0], nominal);

    BOOST_CHECK_EQUAL(ois_1.overnightNominals().size(), Size(1));
    BOOST_CHECK_EQUAL(ois_1.overnightNominals()[0], nominal);

    // amortizing notionals, same schedule

    auto ois_2 = OvernightIndexedSwap(Swap::Payer,
                                      { nominal, nominal/2 },
                                      schedule,
                                      0.03,
                                      Actual360(),
                                      vars.estrIndex);

    BOOST_CHECK_EQUAL(ois_2.fixedSchedule().tenor(), 1*Years);
    BOOST_CHECK_EQUAL(ois_2.overnightSchedule().tenor(), 1*Years);
    BOOST_CHECK_EQUAL(ois_2.paymentFrequency(), Annual);

    BOOST_CHECK_EXCEPTION(ois_2.nominal(), Error,
                          ExpectedErrorMessage("nominal is not constant"));

    BOOST_CHECK_EQUAL(ois_2.nominals().size(), Size(2));
    BOOST_CHECK_EQUAL(ois_2.nominals()[0], nominal);
    BOOST_CHECK_EQUAL(ois_2.nominals()[1], nominal/2);

    BOOST_CHECK_EQUAL(ois_2.fixedNominals().size(), Size(2));
    BOOST_CHECK_EQUAL(ois_2.fixedNominals()[0], nominal);
    BOOST_CHECK_EQUAL(ois_2.fixedNominals()[1], nominal/2);

    BOOST_CHECK_EQUAL(ois_2.overnightNominals().size(), Size(2));
    BOOST_CHECK_EQUAL(ois_2.overnightNominals()[0], nominal);
    BOOST_CHECK_EQUAL(ois_2.overnightNominals()[1], nominal/2);

    // constant notional, different schedules

    const Schedule& fixedSchedule = schedule;
    Schedule overnightSchedule = MakeSchedule()
        .from(spot)
        .to(vars.calendar.advance(spot, 2*Years))
        .withCalendar(vars.calendar)
        .withFrequency(Semiannual);

    auto ois_3 = OvernightIndexedSwap(Swap::Payer,
                                      nominal,
                                      fixedSchedule,
                                      0.03,
                                      Actual360(),
                                      overnightSchedule,
                                      vars.estrIndex);

    BOOST_CHECK_EQUAL(ois_3.fixedSchedule().tenor(), 1*Years);
    BOOST_CHECK_EQUAL(ois_3.overnightSchedule().tenor(), 6*Months);
    BOOST_CHECK_EQUAL(ois_3.paymentFrequency(), Semiannual);

    BOOST_CHECK_EQUAL(ois_3.nominal(), nominal);

    BOOST_CHECK_EQUAL(ois_3.nominals().size(), Size(1));
    BOOST_CHECK_EQUAL(ois_3.nominals()[0], nominal);

    BOOST_CHECK_EQUAL(ois_3.fixedNominals().size(), Size(1));
    BOOST_CHECK_EQUAL(ois_3.fixedNominals()[0], nominal);

    BOOST_CHECK_EQUAL(ois_3.overnightNominals().size(), Size(1));
    BOOST_CHECK_EQUAL(ois_3.overnightNominals()[0], nominal);

    // amortizing notionals, different schedules

    auto ois_4 = OvernightIndexedSwap(Swap::Payer,
                                      { nominal, nominal/2 },
                                      fixedSchedule,
                                      0.03,
                                      Actual360(),
                                      { nominal, nominal, nominal/2, nominal/2 },
                                      overnightSchedule,
                                      vars.estrIndex);

    BOOST_CHECK_EQUAL(ois_4.fixedSchedule().tenor(), 1*Years);
    BOOST_CHECK_EQUAL(ois_4.overnightSchedule().tenor(), 6*Months);
    BOOST_CHECK_EQUAL(ois_4.paymentFrequency(), Semiannual);

    BOOST_CHECK_EXCEPTION(ois_4.nominal(), Error,
                          ExpectedErrorMessage("nominal is not constant"));

    BOOST_CHECK_EXCEPTION(ois_4.nominals(), Error,
                          ExpectedErrorMessage("different nominals"));

    BOOST_CHECK_EQUAL(ois_4.fixedNominals().size(), Size(2));
    BOOST_CHECK_EQUAL(ois_4.fixedNominals()[0], nominal);
    BOOST_CHECK_EQUAL(ois_4.fixedNominals()[1], nominal/2);

    BOOST_CHECK_EQUAL(ois_4.overnightNominals().size(), Size(4));
    BOOST_CHECK_EQUAL(ois_4.overnightNominals()[0], nominal);
    BOOST_CHECK_EQUAL(ois_4.overnightNominals()[1], nominal);
    BOOST_CHECK_EQUAL(ois_4.overnightNominals()[2], nominal/2);
    BOOST_CHECK_EQUAL(ois_4.overnightNominals()[3], nominal/2);
}

BOOST_AUTO_TEST_CASE(testNotifications) {
    BOOST_TEST_MESSAGE("Testing cash-flow notifications for OIS...");

    CommonVars vars;

    Date spot = vars.calendar.advance(vars.today, 2*Days);
    Real nominal = 100000.0;

    Schedule schedule = MakeSchedule()
        .from(spot)
        .to(vars.calendar.advance(spot, 2*Years))
        .withCalendar(vars.calendar)
        .withFrequency(Annual);

    RelinkableHandle<YieldTermStructure> forecast_handle;
    forecast_handle.linkTo(flatRate(0.02, Actual360()));

    RelinkableHandle<YieldTermStructure> discount_handle;
    discount_handle.linkTo(flatRate(0.02, Actual360()));

    auto index = ext::make_shared<Estr>(forecast_handle);

    auto ois = ext::make_shared<OvernightIndexedSwap>(Swap::Payer,
                                                      nominal,
                                                      schedule,
                                                      0.03,
                                                      Actual360(),
                                                      index);
    ois->setPricingEngine(ext::make_shared<DiscountingSwapEngine>(discount_handle));
    ois->NPV();

    Flag flag;
    flag.registerWith(ois);
    flag.lower();

    forecast_handle.linkTo(flatRate(0.03, Actual360()));

    if (!flag.isUp())
        BOOST_FAIL("OIS was not notified of curve change");
}

BOOST_AUTO_TEST_CASE(testMakeOISDefaultSettlementDays) {
    BOOST_TEST_MESSAGE("Testing default settlement days in MakeOIS...");

    Date today(12, May, 2025);
    Settings::instance().evaluationDate() = today;

    // Create all overnight indices
    std::vector<std::pair<std::string, ext::shared_ptr<OvernightIndex>>> indices = {
        // 0-day settlement index
        {"SONIA", ext::make_shared<Sonia>()},
        // 1-day settlement index
        {"CORRA", ext::make_shared<Corra>()},
        // 2-day settlement indices
        {"EONIA", ext::make_shared<Eonia>()},
        {"ESTR", ext::make_shared<Estr>()},
        {"FedFunds", ext::make_shared<FedFunds>()},
        {"SOFR", ext::make_shared<Sofr>()},
        {"AONIA", ext::make_shared<Aonia>()},
        {"TONAR", ext::make_shared<Tonar>()},
        {"SARON", ext::make_shared<Saron>()},
        {"NZOCR", ext::make_shared<Nzocr>()},
        {"DESTR", ext::make_shared<Destr>()},
        {"SWESTR", ext::make_shared<Swestr>()},
        {"KOFR", ext::make_shared<Kofr>()}
    };

    // Test default settlement days
    for (const auto& [name, index] : indices) {
        OvernightIndexedSwap swap = MakeOIS(6 * Months, index).withFixedRate(0.01);
        Date expected;
        if (name == "SONIA") {
            expected = today; // T+0 settlement for SONIA
        } else if (name == "CORRA") {
            expected = today + 1 * Days; // T+1 settlement for CORRA
        } else {
            expected = today + 2 * Days; // T+2 settlement for all others
        }
        BOOST_CHECK_EQUAL(swap.startDate(), expected);

        auto genericIndex = ext::make_shared<OvernightIndex>(
            "Generic", index->fixingDays(), index->currency(), index->fixingCalendar(),
            index->dayCounter());
        OvernightIndexedSwap genericSwap = MakeOIS(6 * Months, genericIndex).withFixedRate(0.01);
        BOOST_TEST_CONTEXT(name) {
            BOOST_CHECK_EQUAL(genericSwap.startDate(), expected);
        }
    }

    // Test manual override
    for (const auto& [name, index] : indices) {
        // Override settlement days: 2 for CORRA, 1 for all others
        Natural settlementDaysOverride = (name == "CORRA") ? 2 : 1;
        OvernightIndexedSwap swap = MakeOIS(6 * Months, index)
                                        .withFixedRate(0.01)
                                        .withSettlementDays(settlementDaysOverride);
        Date expected = today + settlementDaysOverride * Days;
        BOOST_CHECK_EQUAL(swap.startDate(), expected);
    }

    // Test weekend handling
    Date weekend(10, May, 2025); // Saturday
    Settings::instance().evaluationDate() = weekend;

    // Test 0-day settlement index on weekend
    {
        OvernightIndexedSwap swap = MakeOIS(6 * Months, indices[0].second).withFixedRate(0.01); // SONIA
        Date expected(12, May, 2025); // Monday
        BOOST_CHECK_EQUAL(swap.startDate(), expected);
    }

    // Test 1-day settlement index on weekend
    {
        OvernightIndexedSwap swap = MakeOIS(6 * Months, indices[1].second).withFixedRate(0.01); // CORRA
        Date expected(12, May, 2025); // Monday: T+1 from the actual trade date
        BOOST_CHECK_EQUAL(swap.startDate(), expected);
    }

    // Test 2-day settlement index on weekend
    {
        OvernightIndexedSwap swap = MakeOIS(6 * Months, indices[2].second).withFixedRate(0.01); // EONIA
        Date expected(13, May, 2025); // Tuesday: T+2 from the actual trade date
        BOOST_CHECK_EQUAL(swap.startDate(), expected);
    }
}

BOOST_AUTO_TEST_CASE(testMakeOisEndOfMonthRegression2453) {

    /* See https://github.com/lballabio/QuantLib/issues/2453. Before the fix, the swap will roll
     * backwards from 18 December 2028 (instead of 17 December 2028) and create a front stub. */

    BOOST_TEST_MESSAGE("Testing end-of-month regression in MakeOIS...");

    Date today(16, December, 2025);
    Settings::instance().evaluationDate() = today;

    auto aonia =
        ext::make_shared<Aonia>(Handle<YieldTermStructure>(flatRate(0.03, Actual365Fixed())));
    OvernightIndexedSwap swap =
        MakeOIS(3 * Years, aonia).withSettlementDays(1).withEndOfMonth(true);

    BOOST_CHECK_EQUAL(swap.overnightSchedule()[0], Date(17, December, 2025));
    BOOST_CHECK_EQUAL(swap.overnightSchedule()[1], Date(17, December, 2026));
}

BOOST_AUTO_TEST_CASE(testNonstandardSwapConversionPreservesObservationConventions) {

    BOOST_TEST_MESSAGE("Testing preservation of overnight conventions when "
                       "converting to NonstandardSwap...");

    const Date today(30, June, 2025);
    Settings::instance().evaluationDate() = today;
    const Handle<YieldTermStructure> curve(
        ext::make_shared<FlatForward>(today, 0.03, Actual360()));
    const auto sofr = ext::make_shared<Sofr>(curve);
    const Calendar calendar = sofr->fixingCalendar();
    const Date start = calendar.advance(today, 1 * Years);
    const Date end = calendar.advance(start, 2 * Years);
    const Schedule schedule(start, end, 6 * Months, calendar,
                            ModifiedFollowing, ModifiedFollowing,
                            DateGeneration::Forward, false);

    const auto source = ext::make_shared<OvernightIndexedSwap>(
        Swap::Payer, 1.0, schedule, 0.03, Actual360(), sofr, 0.0, 2,
        Following, calendar, true, RateAveraging::Compound, 5, 2, true);
    const auto converted = ext::make_shared<NonstandardSwap>(*source);
    const auto sourceCoupon = ext::dynamic_pointer_cast<OvernightIndexedCoupon>(
        source->overnightLeg().front());
    const auto convertedCoupon =
        ext::dynamic_pointer_cast<OvernightIndexedCoupon>(
            converted->floatingLeg().front());

    BOOST_REQUIRE(sourceCoupon != nullptr);
    BOOST_REQUIRE(convertedCoupon != nullptr);
    BOOST_CHECK_EQUAL(convertedCoupon->fixingDays(), sourceCoupon->fixingDays());
    BOOST_CHECK_EQUAL(convertedCoupon->lockoutDays(), sourceCoupon->lockoutDays());
    BOOST_CHECK_EQUAL(convertedCoupon->applyObservationShift(),
                      sourceCoupon->applyObservationShift());
    BOOST_CHECK_EQUAL_COLLECTIONS(
        convertedCoupon->valueDates().begin(), convertedCoupon->valueDates().end(),
        sourceCoupon->valueDates().begin(), sourceCoupon->valueDates().end());
    BOOST_CHECK_EQUAL_COLLECTIONS(
        convertedCoupon->fixingDates().begin(), convertedCoupon->fixingDates().end(),
        sourceCoupon->fixingDates().begin(), sourceCoupon->fixingDates().end());

    const auto simpleSource = ext::make_shared<OvernightIndexedSwap>(
        Swap::Payer, 1.0, schedule, 0.03, Actual360(), sofr, 0.0, 2,
        Following, calendar, false, RateAveraging::Simple);
    const auto simpleConverted =
        ext::make_shared<NonstandardSwap>(*simpleSource);
    const auto simpleConvertedCoupon =
        ext::dynamic_pointer_cast<OvernightIndexedCoupon>(
            simpleConverted->floatingLeg().front());
    BOOST_REQUIRE(simpleConvertedCoupon != nullptr);
    BOOST_CHECK(simpleConvertedCoupon->averagingMethod() ==
                RateAveraging::Simple);

    const auto engine = ext::make_shared<DiscountingSwapEngine>(curve);
    source->setPricingEngine(engine);
    converted->setPricingEngine(engine);
    simpleSource->setPricingEngine(engine);
    simpleConverted->setPricingEngine(engine);
    QL_CHECK_SMALL(converted->NPV() - source->NPV(), 1.0e-12);
    QL_CHECK_SMALL(simpleConverted->NPV() - simpleSource->NPV(), 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testSettlementDaysEffectiveDateConflict) {
    BOOST_TEST_MESSAGE("Testing that MakeOIS rejects "
                       "settlementDays and effectiveDate together...");

    SavedSettings backup;
    Date today(5, February, 2009);
    Settings::instance().evaluationDate() = today;

    RelinkableHandle<YieldTermStructure> yts;
    yts.linkTo(flatRate(today, 0.05, Actual365Fixed()));

    auto index = ext::make_shared<Estr>(yts);
    Date effectiveDate(9, February, 2009);

    // settlementDays first, then effectiveDate
    BOOST_CHECK_EXCEPTION(
        ext::shared_ptr<OvernightIndexedSwap> swap =
        MakeOIS(5 * Years, index)
                .withFixedRate(0.03)
                .withSettlementDays(2)
                .withEffectiveDate(effectiveDate),
        Error,
        ExpectedErrorMessage("cannot set both"));

    // effectiveDate first, then settlementDays
    BOOST_CHECK_EXCEPTION(
        ext::shared_ptr<OvernightIndexedSwap> swap =
        MakeOIS(5 * Years, index)
                .withFixedRate(0.03)
                .withEffectiveDate(effectiveDate)
                .withSettlementDays(2),
        Error,
        ExpectedErrorMessage("cannot set both"));

    // withSettlementDays alone works
    ext::shared_ptr<OvernightIndexedSwap> swap1 =
        MakeOIS(5 * Years, index)
            .withFixedRate(0.03)
            .withSettlementDays(2);
    BOOST_CHECK(swap1->startDate() != Date());

    // withEffectiveDate alone works
    ext::shared_ptr<OvernightIndexedSwap> swap2 =
        MakeOIS(5 * Years, index)
            .withFixedRate(0.03)
            .withEffectiveDate(effectiveDate);
    BOOST_CHECK_EQUAL(swap2->startDate(), effectiveDate);

    // neither set (constructor defaults) works
    ext::shared_ptr<OvernightIndexedSwap> swap3 =
        MakeOIS(5 * Years, index)
        .withFixedRate(0.03);
    BOOST_CHECK(swap3->startDate() != Date());
}

BOOST_AUTO_TEST_CASE(testRoundingPrecision) {

    BOOST_TEST_MESSAGE("Testing rounding of the compounded rate in overnight-indexed swaps...");

    CommonVars vars;

    Integer precision = 6;
    Rate fixedRate = 0.03;
    Period length = 2 * Years;

    ext::shared_ptr<OvernightIndexedSwap> plainSwap =
        vars.makeSwap(length, fixedRate, 0.0, false);
    ext::shared_ptr<OvernightIndexedSwap> roundedSwap =
        vars.makeSwap(length, fixedRate, 0.0, false, Date(), 0,
                      RateAveraging::Compound, precision);

    BOOST_CHECK(roundedSwap->roundingPrecision() == std::optional<Integer>(precision));
    BOOST_CHECK(!plainSwap->roundingPrecision());

    ClosestRounding round(precision);
    bool anyRoundingApplied = false;
    for (Size i = 0; i < roundedSwap->overnightLeg().size(); ++i) {
        auto rounded = ext::dynamic_pointer_cast<Coupon>(roundedSwap->overnightLeg()[i]);
        auto plain = ext::dynamic_pointer_cast<Coupon>(plainSwap->overnightLeg()[i]);

        // the projected rate is not affected by the rounding...
        if (std::fabs(rounded->rate() - plain->rate()) > 1.0e-15)
            BOOST_ERROR("rounding changed the projected rate:"
                        << std::setprecision(12)
                        << "\n    without rounding: " << plain->rate()
                        << "\n    with rounding:    " << rounded->rate());

        // ...but the amount is computed off the rounded rate
        Real expected = rounded->nominal() * round(rounded->rate()) * rounded->accrualPeriod();
        if (std::fabs(rounded->amount() - expected) > 1.0e-10)
            BOOST_ERROR("amount not consistent with the rounded rate:"
                        << std::setprecision(12)
                        << "\n    expected:   " << expected
                        << "\n    calculated: " << rounded->amount());

        if (rounded->amount() != plain->amount())
            anyRoundingApplied = true;
    }
    if (!anyRoundingApplied)
        BOOST_ERROR("all coupon amounts unchanged; "
                    "rounding precision was not propagated to the overnight leg");

    // the engine prices off the rounded amounts, so the leg NPV
    // remains consistent with the discounted sum of the cashflows
    Real calculated = roundedSwap->overnightLegNPV();
    Real expectedNPV = 0.0;
    for (const auto& cf : roundedSwap->overnightLeg())
        expectedNPV += cf->amount() * vars.estrTermStructure->discount(cf->date());
    if (std::fabs(calculated - expectedNPV) > 1.0e-10)
        BOOST_ERROR("overnight-leg NPV inconsistent with discounted rounded cashflows:"
                    << std::setprecision(12)
                    << "\n    NPV:            " << calculated
                    << "\n    discounted sum: " << expectedNPV);

    // MakeOIS solves the ATM rate on the same rounded coupons the
    // returned swap is built with, so the swap is at market
    ext::shared_ptr<OvernightIndexedSwap> atmSwap =
        vars.makeSwap(length, Null<Rate>(), 0.0, false, Date(), 0,
                      RateAveraging::Compound, precision);
    if (std::fabs(atmSwap->NPV()) > 1.0e-10)
        BOOST_ERROR("ATM swap with rounding does not price to zero:"
                    << std::setprecision(12)
                    << "\n    NPV: " << atmSwap->NPV());

    // the constructor propagates the rounding precision like MakeOIS
    OvernightIndexedSwap ctorSwap(Swap::Payer, vars.nominal,
                                  roundedSwap->fixedSchedule(),
                                  fixedRate, vars.fixedEstrDayCount,
                                  roundedSwap->overnightSchedule(),
                                  vars.estrIndex, 0.0, 0, Following,
                                  Calendar(), false, RateAveraging::Compound,
                                  Null<Natural>(), 0, false, precision);
    for (Size i = 0; i < ctorSwap.overnightLeg().size(); ++i) {
        Real viaCtor = ctorSwap.overnightLeg()[i]->amount();
        Real viaMakeOIS = roundedSwap->overnightLeg()[i]->amount();
        if (viaCtor != viaMakeOIS)
            BOOST_ERROR("constructor and MakeOIS produce different rounded amounts:"
                        << std::setprecision(12)
                        << "\n    constructor: " << viaCtor
                        << "\n    MakeOIS:     " << viaMakeOIS);
    }
}

BOOST_AUTO_TEST_CASE(testSpotDateFromNonBusinessEvaluationDate) {

    BOOST_TEST_MESSAGE("Testing that the OIS spot date is calculated from "
                       "the actual evaluation date when the latter is not a "
                       "business day...");

    // Saturday
    Date today(20, June, 2026);
    Settings::instance().evaluationDate() = today;

    auto index = ext::make_shared<Estr>();
    Calendar calendar = index->fixingCalendar();

    // settlement days are counted from the actual trade date,
    // not from the next business day
    Date expectedStart = calendar.advance(today, 2 * Days);

    ext::shared_ptr<OvernightIndexedSwap> swap =
        MakeOIS(1 * Years, index).withFixedRate(0.03).withSettlementDays(2);

    if (swap->startDate() != expectedStart)
        BOOST_FAIL("OIS start date not calculated from the actual "
                   "evaluation date:\n"
                   "    expected: " << expectedStart << "\n"
                   "    obtained: " << swap->startDate());
}

BOOST_AUTO_TEST_CASE(testSettlementCalendar) {

    BOOST_TEST_MESSAGE("Testing that the OIS spot date can be calculated "
                       "on an explicit settlement calendar...");

    // 3 July 2026 is a TARGET business day, but a US holiday
    // (Independence Day observed), so the settlement calendar and the
    // index fixing calendar diverge between here and the spot date.
    Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;

    auto index = ext::make_shared<Estr>();
    Calendar settlementCalendar =
        JointCalendar(TARGET(), UnitedStates(UnitedStates::Settlement));

    Date expectedStart = settlementCalendar.advance(today, 2 * Days);

    ext::shared_ptr<OvernightIndexedSwap> swap =
        MakeOIS(1 * Years, index)
            .withFixedRate(0.03)
            .withSettlementDays(2)
            .withSettlementCalendar(settlementCalendar);

    if (swap->startDate() != expectedStart)
        BOOST_FAIL("OIS start date not calculated on the settlement "
                   "calendar:\n"
                   "    expected: " << expectedStart << "\n"
                   "    obtained: " << swap->startDate());

    // sanity check: the two calendars must actually diverge here
    BOOST_CHECK(expectedStart !=
                index->fixingCalendar().advance(today, 2 * Days));
}

struct DiPreVars {
    // DI x Pré setup: flat 12% curve, exponential on business days
    Date today;
    Calendar calendar = Brazil();
    DayCounter dayCounter = Business252(Brazil());
    Rate flatRate = 0.12;
    Real nominal = 1000000.0;
    RelinkableHandle<YieldTermStructure> curve;
    ext::shared_ptr<OvernightIndex> index;
    ext::shared_ptr<PricingEngine> engine;

    DiPreVars() {
        today = Date(5, January, 2026);
        Settings::instance().evaluationDate() = today;
        curve.linkTo(
            ext::make_shared<FlatForward>(today, flatRate, dayCounter, Compounded, Annual));
        index = ext::make_shared<Cdi>(curve);
        engine = ext::make_shared<DiscountingSwapEngine>(curve);
    }

    Schedule makeSchedule(const Period& length, Frequency frequency) const {
        DateGeneration::Rule rule =
            frequency == Once ? DateGeneration::Zero : DateGeneration::Backward;
        return Schedule(today, today + length, Period(frequency), calendar, Following, Following,
                        rule, false);
    }

    ext::shared_ptr<OvernightIndexedSwap> makeSwap(const Period& length,
                                                   Rate fixedRate,
                                                   Frequency fixedFrequency,
                                                   Frequency overnightFrequency,
                                                   Compounding fixedCompounding) const {
        auto swap = ext::make_shared<OvernightIndexedSwap>(
            Swap::Payer, nominal, makeSchedule(length, fixedFrequency), fixedRate, dayCounter,
            makeSchedule(length, overnightFrequency), index, 0.0, 0, Following, Calendar(), false,
            RateAveraging::Compound, Null<Natural>(), 0, false, std::nullopt, fixedCompounding,
            Annual);
        swap->setPricingEngine(engine);
        return swap;
    }
};

BOOST_AUTO_TEST_CASE(testFixedLegCompoundingDefaults) {

    BOOST_TEST_MESSAGE("Testing that OIS fixed coupons accrue simple interest by default...");

    DiPreVars vars;

    Rate fixedRate = 0.11;
    Schedule schedule = vars.makeSchedule(5 * Years, Annual);

    OvernightIndexedSwap swap(Swap::Payer, vars.nominal, schedule, fixedRate, vars.dayCounter,
                              vars.index);
    swap.setPricingEngine(vars.engine);

    BOOST_CHECK(swap.fixedCompounding() == Simple);
    BOOST_CHECK(swap.fixedCompoundingFrequency() == Annual);

    // the fixed leg as built before the compounding parameters were added
    Leg expected = FixedRateLeg(schedule)
                       .withNotionals(vars.nominal)
                       .withCouponRates(fixedRate, vars.dayCounter)
                       .withPaymentAdjustment(Following)
                       .withPaymentLag(0)
                       .withPaymentCalendar(schedule.calendar());

    const Leg& fixedLeg = swap.fixedLeg();
    BOOST_REQUIRE_EQUAL(fixedLeg.size(), expected.size());
    for (Size i = 0; i < fixedLeg.size(); ++i) {
        BOOST_CHECK_EQUAL(fixedLeg[i]->date(), expected[i]->date());
        BOOST_CHECK_EQUAL(fixedLeg[i]->amount(), expected[i]->amount());
        auto coupon = ext::dynamic_pointer_cast<FixedRateCoupon>(fixedLeg[i]);
        BOOST_CHECK(coupon->interestRate().compounding() == Simple);
    }

    // the fair rate is still the linear one
    static const Spread basisPoint = 1.0e-4;
    Rate linearFairRate = fixedRate - swap.NPV() / (swap.fixedLegBPS() / basisPoint);
    BOOST_CHECK_EQUAL(swap.fairRate(), linearFairRate);
}

BOOST_AUTO_TEST_CASE(testDiPreZeroCouponFairRate) {

    BOOST_TEST_MESSAGE("Testing fair rate of zero-coupon DI x Pre swaps...");

    DiPreVars vars;

    // simple interest on the fixed leg overstates the fair rate...
    auto simpleSwap = vars.makeSwap(5 * Years, 0.10, Once, Once, Simple);
    BOOST_CHECK(simpleSwap->fairRate() > vars.flatRate + 0.01);

    // ...while exponential compounding on business days recovers the curve rate
    Real tolerance = 1.0e-12;
    for (Integer years : {1, 2, 5, 10}) {
        Period length = years * Years;
        auto swap = vars.makeSwap(length, 0.10, Once, Once, Compounded);
        BOOST_REQUIRE_EQUAL(swap->fixedLeg().size(), 1U);
        if (std::fabs(swap->fairRate() - vars.flatRate) > tolerance)
            BOOST_ERROR("unexpected fair rate for zero-coupon DI x Pre swap:"
                        << std::setprecision(12) << "\n    length:     " << length
                        << "\n    fair rate:  " << swap->fairRate()
                        << "\n    expected:   " << vars.flatRate);

        auto atmSwap = vars.makeSwap(length, swap->fairRate(), Once, Once, Compounded);
        // nominal is 1M; this is 1e-12 in relative terms
        if (std::fabs(atmSwap->NPV()) > 1.0e-6)
            BOOST_ERROR("non-zero NPV for DI x Pre swap at its fair rate:"
                        << std::setprecision(12) << "\n    length:     " << length
                        << "\n    fair rate:  " << swap->fairRate()
                        << "\n    NPV:        " << atmSwap->NPV());
    }
}

BOOST_AUTO_TEST_CASE(testDiPreMultiCouponFairRate) {

    BOOST_TEST_MESSAGE("Testing fair rate of DI x Pre swaps with several fixed coupons...");

    DiPreVars vars;

    Period length = 5 * Years;

    // with matching schedules, each fixed coupon offsets its floating counterpart at 12%
    auto swap = vars.makeSwap(length, 0.10, Annual, Annual, Compounded);
    BOOST_REQUIRE_EQUAL(swap->fixedLeg().size(), 5U);
    if (std::fabs(swap->fairRate() - vars.flatRate) > 1.0e-10)
        BOOST_ERROR("unexpected fair rate for DI x Pre swap with annual fixed coupons:"
                    << std::setprecision(12) << "\n    fair rate:  " << swap->fairRate()
                    << "\n    expected:   " << vars.flatRate);

    // annual fixed coupons vs a zero-coupon floating leg: the fair rate
    // is no longer the curve rate, but the swap must be at par there
    for (Frequency overnightFrequency : {Annual, Once}) {
        auto offSwap = vars.makeSwap(length, 0.10, Annual, overnightFrequency, Compounded);
        auto atmSwap =
            vars.makeSwap(length, offSwap->fairRate(), Annual, overnightFrequency, Compounded);
        if (std::fabs(atmSwap->NPV()) > 1.0e-6)
            BOOST_ERROR("non-zero NPV for DI x Pre swap at its fair rate:"
                        << std::setprecision(12)
                        << "\n    overnight frequency: " << overnightFrequency
                        << "\n    fair rate:           " << offSwap->fairRate()
                        << "\n    NPV:                 " << atmSwap->NPV());
    }
}

BOOST_AUTO_TEST_CASE(testDiPreFixedCouponAmount) {

    BOOST_TEST_MESSAGE("Testing fixed coupon amounts of DI x Pre swaps...");

    DiPreVars vars;

    Rate fixedRate = 0.1375;

    // from 5 January 2026 to 5 February 2026 there are 23 Brazilian
    // business days (no holidays, Carnival falls on February 16th-17th)
    Schedule schedule(Date(5, January, 2026), Date(5, February, 2026), Period(Once), vars.calendar,
                      Following, Following, DateGeneration::Zero, false);
    BOOST_REQUIRE_EQUAL(vars.dayCounter.dayCount(schedule.startDate(), schedule.endDate()), 23);

    OvernightIndexedSwap swap(Swap::Payer, vars.nominal, schedule, fixedRate, vars.dayCounter,
                              vars.index, 0.0, 0, Following, Calendar(), false,
                              RateAveraging::Compound, Null<Natural>(), 0, false, std::nullopt,
                              Compounded, Annual);

    BOOST_CHECK(swap.fixedCompounding() == Compounded);
    BOOST_CHECK(swap.fixedCompoundingFrequency() == Annual);

    BOOST_REQUIRE_EQUAL(swap.fixedLeg().size(), 1U);
    Real expected = vars.nominal * (std::pow(1.0 + fixedRate, 23.0 / 252.0) - 1.0);
    QL_CHECK_CLOSE(swap.fixedLeg()[0]->amount(), expected, 1.0e-12);

    // longer swap, business days counted on the calendar
    auto longSwap = vars.makeSwap(5 * Years, fixedRate, Once, Once, Compounded);
    Schedule longSchedule = longSwap->fixedSchedule();
    Date::serial_type n =
        vars.calendar.businessDaysBetween(longSchedule.startDate(), longSchedule.endDate());
    expected = vars.nominal * (std::pow(1.0 + fixedRate, Real(n) / 252.0) - 1.0);
    QL_CHECK_CLOSE(longSwap->fixedLeg()[0]->amount(), expected, 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testMakeOisWithFixedLegCompounding) {

    BOOST_TEST_MESSAGE("Testing MakeOIS with fixed-leg compounding...");

    DiPreVars vars;

    Rate fixedRate = 0.1375;

    for (Frequency frequency : {Once, Annual}) {
        ext::shared_ptr<OvernightIndexedSwap> swap =
            MakeOIS(5 * Years, vars.index)
                .withEffectiveDate(vars.today)
                .withNominal(vars.nominal)
                .withFixedRate(fixedRate)
                .withPaymentFrequency(frequency)
                .withFixedLegDayCount(vars.dayCounter)
                .withFixedLegCompounding(Compounded, Annual)
                .withDiscountingTermStructure(vars.curve);

        BOOST_CHECK(swap->fixedCompounding() == Compounded);
        BOOST_CHECK(swap->fixedCompoundingFrequency() == Annual);

        OvernightIndexedSwap expected(swap->type(), vars.nominal, swap->fixedSchedule(), fixedRate,
                                      vars.dayCounter, swap->overnightSchedule(), vars.index, 0.0,
                                      0, Following, Calendar(), false, RateAveraging::Compound,
                                      Null<Natural>(), 0, false, std::nullopt, Compounded, Annual);
        expected.setPricingEngine(vars.engine);

        BOOST_REQUIRE_EQUAL(swap->fixedLeg().size(), expected.fixedLeg().size());
        for (Size i = 0; i < swap->fixedLeg().size(); ++i) {
            BOOST_CHECK_EQUAL(swap->fixedLeg()[i]->date(), expected.fixedLeg()[i]->date());
            BOOST_CHECK_EQUAL(swap->fixedLeg()[i]->amount(), expected.fixedLeg()[i]->amount());
        }
        QL_CHECK_CLOSE(swap->fairRate(), expected.fairRate(), 1.0e-12);

        // without a fixed rate, MakeOIS uses the fair one
        ext::shared_ptr<OvernightIndexedSwap> atmSwap =
            MakeOIS(5 * Years, vars.index)
                .withEffectiveDate(vars.today)
                .withNominal(vars.nominal)
                .withPaymentFrequency(frequency)
                .withFixedLegDayCount(vars.dayCounter)
                .withFixedLegCompounding(Compounded, Annual)
                .withDiscountingTermStructure(vars.curve);

        if (std::fabs(atmSwap->fixedRate() - vars.flatRate) > 1.0e-10)
            BOOST_ERROR("unexpected fixed rate for ATM DI x Pre swap from MakeOIS:"
                        << std::setprecision(12) << "\n    payment frequency: " << frequency
                        << "\n    fixed rate:        " << atmSwap->fixedRate()
                        << "\n    expected:          " << vars.flatRate);
        if (std::fabs(atmSwap->NPV()) > 1.0e-6)
            BOOST_ERROR("non-zero NPV for ATM DI x Pre swap from MakeOIS:"
                        << std::setprecision(12) << "\n    payment frequency: " << frequency
                        << "\n    NPV:               " << atmSwap->NPV());
    }
}

BOOST_AUTO_TEST_CASE(testBootstrapWithFixedLegCompounding) {

    BOOST_TEST_MESSAGE("Testing OIS bootstrap over DI x Pre quotes...");

    DiPreVars vars;

    Rate quote = 0.12;
    Integer lengths[] = {1, 2, 3, 5, 10};

    for (Frequency frequency : {Once, Annual}) {
        std::vector<ext::shared_ptr<RateHelper>> helpers;
        for (Integer years : lengths) {
            helpers.push_back(ext::make_shared<OISRateHelper>(
                0, years * Years, makeQuoteHandle(quote), vars.index, Handle<YieldTermStructure>(),
                false, 0, Following, frequency, Calendar(), 0 * Days, 0.0, Pillar::LastRelevantDate,
                Date(), RateAveraging::Compound, std::nullopt, std::nullopt, Calendar(),
                Null<Natural>(), 0, false, ext::shared_ptr<FloatingRateCouponPricer>(),
                DateGeneration::Backward, Calendar(), ModifiedFollowing, vars.dayCounter,
                Compounded, Annual));
        }

        PiecewiseYieldCurve<Discount, LogLinear> curve(vars.today, helpers, vars.dayCounter);

        for (const auto& helper : helpers) {
            Date pillar = helper->pillarDate();
            Rate zeroRate = curve.zeroRate(pillar, vars.dayCounter, Compounded, Annual).rate();
            if (std::fabs(zeroRate - quote) > 1.0e-10)
                BOOST_ERROR("unexpected zero rate after DI x Pre bootstrap:"
                            << std::setprecision(12) << "\n    payment frequency: " << frequency
                            << "\n    pillar:            " << pillar << "\n    zero rate:         "
                            << zeroRate << "\n    expected:          " << quote);
            if (std::fabs(helper->quoteError()) > 1.0e-10)
                BOOST_ERROR("unexpected quote error after DI x Pre bootstrap:"
                            << std::setprecision(12) << "\n    payment frequency: " << frequency
                            << "\n    pillar:            " << pillar
                            << "\n    quote error:       " << helper->quoteError());
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
