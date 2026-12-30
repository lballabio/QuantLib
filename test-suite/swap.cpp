/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2003, 2004, 2007 StatPro Italia srl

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
#include <ql/instruments/vanillaswap.hpp>
#include <ql/pricingengines/swap/cvaswapengine.hpp>
#include <ql/pricingengines/swap/discountingswapengine.hpp>
#include <ql/termstructures/credit/flathazardrate.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/daycounters/thirty360.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <ql/time/daycounters/simpledaycounter.hpp>
#include <ql/time/schedule.hpp>
#include <ql/indexes/ibor/euribor.hpp>
#include <ql/cashflows/iborcoupon.hpp>
#include <ql/cashflows/cashflowvectors.hpp>
#include <ql/termstructures/volatility/optionlet/constantoptionletvol.hpp>
#include <ql/utilities/dataformatters.hpp>
#include <ql/cashflows/cashflows.hpp>
#include <ql/cashflows/couponpricer.hpp>
#include <ql/currencies/europe.hpp>
#include <ql/currencies/asia.hpp>
#include <ql/instruments/makevanillaswap.hpp>
#include <ql/indexes/ibor/bbsw.hpp>
#include <ql/indexes/ibor/gbplibor.hpp>
#include <ql/indexes/iborindex.hpp>
#include <ql/time/calendars/taiwan.hpp>
#include <ql/time/calendars/target.hpp>
#include <ql/time/calendars/unitedstates.hpp>
#include <ql/time/calendars/jointcalendar.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(SwapTests)

struct CommonVars {
    // global data
    Date today, settlement;
    Swap::Type type;
    Real nominal;
    Calendar calendar;
    BusinessDayConvention fixedConvention, floatingConvention;
    Frequency fixedFrequency, floatingFrequency;
    DayCounter fixedDayCount;
    ext::shared_ptr<IborIndex> index;
    Natural settlementDays;
    RelinkableHandle<YieldTermStructure> termStructure;

    // utilities
    ext::shared_ptr<VanillaSwap>
    makeSwap(Integer length, Rate fixedRate, Spread floatingSpread, DateGeneration::Rule rule = DateGeneration::Forward) const {
        Date maturity = calendar.advance(settlement,length,Years,
                                         floatingConvention);
        Schedule fixedSchedule(settlement,maturity,Period(fixedFrequency),
                               calendar,fixedConvention,fixedConvention, rule, false);
        Schedule floatSchedule(settlement,maturity,
                               Period(floatingFrequency),
                               calendar,floatingConvention,
                               floatingConvention, rule, false);
        ext::shared_ptr<VanillaSwap> swap(
                new VanillaSwap(type, nominal,
                                fixedSchedule, fixedRate, fixedDayCount,
                                floatSchedule, index, floatingSpread,
                                index->dayCounter()));
        swap->setPricingEngine(ext::shared_ptr<PricingEngine>(
                                  new DiscountingSwapEngine(termStructure)));
        return swap;
    }

    CommonVars() {
        type = Swap::Payer;
        settlementDays = 2;
        nominal = 100.0;
        fixedConvention = Unadjusted;
        floatingConvention = ModifiedFollowing;
        fixedFrequency = Annual;
        floatingFrequency = Semiannual;
        fixedDayCount = Thirty360(Thirty360::BondBasis);
        index = ext::shared_ptr<IborIndex>(new
                Euribor(Period(floatingFrequency), termStructure));
        calendar = index->fixingCalendar();
        today = calendar.adjust(Settings::instance().evaluationDate());
        settlement = calendar.advance(today,settlementDays,Days);
        termStructure.linkTo(flatRate(settlement,0.05,Actual365Fixed()));
    }
};


BOOST_AUTO_TEST_CASE(testFairRate) {

    BOOST_TEST_MESSAGE("Testing vanilla-swap calculation of fair fixed rate...");

    CommonVars vars;

    Integer lengths[] = { 1, 2, 5, 10, 20 };
    Spread spreads[] = { -0.001, -0.01, 0.0, 0.01, 0.001 };

    for (int& length : lengths) {
        for (Real spread : spreads) {

            ext::shared_ptr<VanillaSwap> swap = vars.makeSwap(length, 0.0, spread);
            swap = vars.makeSwap(length, swap->fairRate(), spread);
            if (std::fabs(swap->NPV()) > 1.0e-10) {
                BOOST_ERROR("recalculating with implied rate:\n"
                            << std::setprecision(2) << "    length: " << length << " years\n"
                            << "    floating spread: " << io::rate(spread) << "\n"
                            << "    swap value: " << swap->NPV());
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testFairSpread) {

    BOOST_TEST_MESSAGE("Testing vanilla-swap calculation of "
                       "fair floating spread...");

    CommonVars vars;

    Integer lengths[] = { 1, 2, 5, 10, 20 };
    Rate rates[] = { 0.04, 0.05, 0.06, 0.07 };

    for (int& length : lengths) {
        for (Real j : rates) {

            ext::shared_ptr<VanillaSwap> swap = vars.makeSwap(length, j, 0.0);
            swap = vars.makeSwap(length, j, swap->fairSpread());
            if (std::fabs(swap->NPV()) > 1.0e-10) {
                BOOST_ERROR("recalculating with implied spread:\n"
                            << std::setprecision(2) << "    length: " << length << " years\n"
                            << "    fixed rate: " << io::rate(j) << "\n"
                            << "    swap value: " << swap->NPV());
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testRateDependency) {

    BOOST_TEST_MESSAGE("Testing vanilla-swap dependency on fixed rate...");

    CommonVars vars;

    Integer lengths[] = { 1, 2, 5, 10, 20 };
    Spread spreads[] = { -0.001, -0.01, 0.0, 0.01, 0.001 };
    Rate rates[] = { 0.03, 0.04, 0.05, 0.06, 0.07 };

    for (int& length : lengths) {
        for (Real spread : spreads) {
            // store the results for different rates...
            std::vector<Real> swap_values;
            for (Real rate : rates) {
                ext::shared_ptr<VanillaSwap> swap = vars.makeSwap(length, rate, spread);
                swap_values.push_back(swap->NPV());
            }
            // and check that they go the right way
            auto it = std::adjacent_find(swap_values.begin(), swap_values.end(), std::less<>());
            if (it != swap_values.end()) {
                Size n = it - swap_values.begin();
                BOOST_ERROR("NPV is increasing with the fixed rate in a swap: \n"
                            << "    length: " << length << " years\n"
                            << "    value:  " << swap_values[n]
                            << " paying fixed rate: " << io::rate(rates[n]) << "\n"
                            << "    value:  " << swap_values[n + 1]
                            << " paying fixed rate: " << io::rate(rates[n + 1]));
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testSpreadDependency) {

    BOOST_TEST_MESSAGE("Testing vanilla-swap dependency on floating spread...");

    CommonVars vars;

    Integer lengths[] = { 1, 2, 5, 10, 20 };
    Rate rates[] = { 0.04, 0.05, 0.06, 0.07 };
    Spread spreads[] = { -0.01, -0.002, -0.001, 0.0, 0.001, 0.002, 0.01 };

    for (int& length : lengths) {
        for (Real j : rates) {
            // store the results for different spreads...
            std::vector<Real> swap_values;
            for (Real spread : spreads) {
                ext::shared_ptr<VanillaSwap> swap = vars.makeSwap(length, j, spread);
                swap_values.push_back(swap->NPV());
            }
            // and check that they go the right way
            auto it =
                std::adjacent_find(swap_values.begin(), swap_values.end(), std::greater<>());
            if (it != swap_values.end()) {
                Size n = it - swap_values.begin();
                BOOST_ERROR("NPV is decreasing with the floating spread in a swap: \n"
                            << "    length: " << length << " years\n"
                            << "    value:  " << swap_values[n]
                            << " receiving spread: " << io::rate(spreads[n]) << "\n"
                            << "    value:  " << swap_values[n + 1]
                            << " receiving spread: " << io::rate(spreads[n + 1]));
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testInArrears) {

    BOOST_TEST_MESSAGE("Testing in-arrears swap calculation...");

    CommonVars vars;

    /* See Hull, 4th ed., page 550
       Note: the calculation in the book is wrong (work out the
       adjustment and you'll get 0.05 + 0.000115 T1)
    */

    Date maturity = vars.today + 5*Years;
    Calendar calendar = NullCalendar();
    Schedule schedule(vars.today, maturity,Period(Annual),calendar,
                      Following,Following,
                      DateGeneration::Forward,false);
    DayCounter dayCounter = SimpleDayCounter();
    std::vector<Real> nominals(1, 100000000.0);
    ext::shared_ptr<IborIndex> index(new IborIndex("dummy", 1*Years, 0,
                                             EURCurrency(), calendar,
                                             Following, false, dayCounter,
                                             vars.termStructure));
    Rate oneYear = 0.05;
    Rate r = std::log(1.0+oneYear);
    vars.termStructure.linkTo(flatRate(vars.today,r,dayCounter));


    std::vector<Rate> coupons(1, oneYear);
    Leg fixedLeg = FixedRateLeg(schedule)
        .withNotionals(nominals)
        .withCouponRates(coupons, dayCounter);

    std::vector<Real> gearings;
    std::vector<Rate> spreads;
    Natural fixingDays = 0;

    Volatility capletVolatility = 0.22;
    Handle<OptionletVolatilityStructure> vol(
        ext::shared_ptr<OptionletVolatilityStructure>(new
            ConstantOptionletVolatility(vars.today, NullCalendar(), Following,
                                        capletVolatility, dayCounter)));
    ext::shared_ptr<IborCouponPricer> pricer(new
        BlackIborCouponPricer(vol));

    Leg floatingLeg = IborLeg(schedule, index)
        .withNotionals(nominals)
        .withPaymentDayCounter(dayCounter)
        .withFixingDays(fixingDays)
        .withGearings(gearings)
        .withSpreads(spreads)
        .inArrears();
    setCouponPricer(floatingLeg, pricer);

    Swap swap(floatingLeg,fixedLeg);
    swap.setPricingEngine(ext::shared_ptr<PricingEngine>(
                              new DiscountingSwapEngine(vars.termStructure)));

    Decimal storedValue = -144813.0;
    Real tolerance = 1.0;

    if (std::fabs(swap.NPV()-storedValue) > tolerance)
        BOOST_ERROR("Wrong NPV calculation:\n"
                    << "    expected:   " << storedValue << "\n"
                    << "    calculated: " << swap.NPV());
}

BOOST_AUTO_TEST_CASE(testCachedValue) {

    BOOST_TEST_MESSAGE("Testing vanilla-swap calculation against cached value...");

    bool usingAtParCoupons = IborCoupon::Settings::instance().usingAtParCoupons();

    CommonVars vars;

    vars.today = Date(17,June,2002);
    Settings::instance().evaluationDate() = vars.today;
    vars.settlement =
        vars.calendar.advance(vars.today,vars.settlementDays,Days);
    vars.termStructure.linkTo(flatRate(vars.settlement,0.05,Actual365Fixed()));

    ext::shared_ptr<VanillaSwap> swap = vars.makeSwap(10, 0.06, 0.001);

    if (swap->numberOfLegs() != 2)
        BOOST_ERROR("failed to return correct number of legs:\n"
                    << std::fixed << std::setprecision(12)
                    << "    calculated: " << swap->numberOfLegs() << "\n"
                    << "    expected:   " << 2);

    Real cachedNPV = usingAtParCoupons ? -5.872863313209 : -5.872342992212;

    if (std::fabs(swap->NPV()-cachedNPV) > 1.0e-11)
        BOOST_ERROR("failed to reproduce cached swap value:\n"
                    << std::fixed << std::setprecision(12)
                    << "    calculated: " << swap->NPV() << "\n"
                    << "    expected:   " << cachedNPV);
}

BOOST_AUTO_TEST_CASE(testThirdWednesdayAdjustment) {

    BOOST_TEST_MESSAGE("Testing third-Wednesday adjustment...");

    CommonVars vars;

    ext::shared_ptr<VanillaSwap> swap = vars.makeSwap(1, 0.0, -0.001, DateGeneration::ThirdWednesdayInclusive);

    if (swap->floatingSchedule().startDate() != Date(16, September, 2015)) {
        BOOST_ERROR("Wrong Start Date " << swap->floatingSchedule().startDate());
    }

     if (swap->floatingSchedule().endDate() != Date(21, September, 2016)) {
        BOOST_ERROR("Wrong End Date " << swap->floatingSchedule().endDate());
    }
}

BOOST_AUTO_TEST_CASE(testNotifications) {
    BOOST_TEST_MESSAGE("Testing cash-flow notifications for vanilla swap...");

    CommonVars vars;

    Date spot = vars.calendar.advance(vars.today, 2*Days);
    Real nominal = 100000.0;

    Schedule schedule = MakeSchedule()
        .from(spot)
        .to(vars.calendar.advance(spot, 2*Years))
        .withCalendar(vars.calendar)
        .withFrequency(Semiannual);

    RelinkableHandle<YieldTermStructure> forecast_handle;
    forecast_handle.linkTo(flatRate(0.02, Actual365Fixed()));

    RelinkableHandle<YieldTermStructure> discount_handle;
    discount_handle.linkTo(flatRate(0.02, Actual365Fixed()));
    
    auto index = ext::make_shared<Euribor6M>(forecast_handle);
    
    auto swap = ext::make_shared<VanillaSwap>(Swap::Payer,
                                              nominal,
                                              schedule,
                                              0.03,
                                              Actual365Fixed(),
                                              schedule,
                                              index,
                                              0.0,
                                              Actual365Fixed());
    swap->setPricingEngine(ext::make_shared<DiscountingSwapEngine>(discount_handle));
    swap->NPV();

    Flag flag;
    flag.registerWith(swap);
    flag.lower();

    forecast_handle.linkTo(flatRate(0.03, Actual365Fixed()));

    if (!flag.isUp())
        BOOST_FAIL("swap was not notified of curve change");
}

BOOST_AUTO_TEST_CASE(testFixedTenorInferenceWithTerminationDate) {
    BOOST_TEST_MESSAGE("Testing MakeVanillaSwap fixed-tenor inference "
                       "with explicit termination date...");

    SavedSettings backup;
    Date today(15, January, 2026);
    Settings::instance().evaluationDate() = today;

    RelinkableHandle<YieldTermStructure> yts;
    yts.linkTo(flatRate(0.03, Actual365Fixed()));

    auto gbpIndex = ext::make_shared<GBPLibor>(6 * Months, yts);
    auto audIndex = ext::make_shared<Bbsw>(6 * Months, yts);

    Date startDate(19, January, 2026);

    // GBP 10Y: should infer Semiannual (6M) fixed tenor
    Date endDate10Y = startDate + 10 * Years;
    ext::shared_ptr<VanillaSwap> gbp10Y =
        MakeVanillaSwap(10 * Years, gbpIndex)
            .withFixedRate(0.03)
            .withEffectiveDate(startDate)
            .withTerminationDate(endDate10Y);
    Size gbp10YPeriods = gbp10Y->fixedSchedule().size() - 1;
    if (gbp10YPeriods != 20)
        BOOST_FAIL("GBP 10Y swap via withTerminationDate: expected 20 "
                   "fixed periods (Semiannual), got " << gbp10YPeriods);

    // GBP 6M: should infer Annual (1Y) fixed tenor
    Date endDate6M = startDate + 6 * Months;
    ext::shared_ptr<VanillaSwap> gbp6M =
        MakeVanillaSwap(6 * Months, gbpIndex)
            .withFixedRate(0.03)
            .withEffectiveDate(startDate)
            .withTerminationDate(endDate6M);
    Size gbp6MPeriods = gbp6M->fixedSchedule().size() - 1;
    if (gbp6MPeriods != 1)
        BOOST_FAIL("GBP 6M swap via withTerminationDate: expected 1 "
                   "fixed period (Annual), got " << gbp6MPeriods);

    // AUD 5Y: should infer Semiannual (6M) fixed tenor
    Date endDate5Y = startDate + 5 * Years;
    ext::shared_ptr<VanillaSwap> aud5Y =
        MakeVanillaSwap(5 * Years, audIndex)
            .withFixedRate(0.03)
            .withEffectiveDate(startDate)
            .withTerminationDate(endDate5Y);
    Size aud5YPeriods = aud5Y->fixedSchedule().size() - 1;
    if (aud5YPeriods != 10)
        BOOST_FAIL("AUD 5Y swap via withTerminationDate: expected 10 "
                   "fixed periods (Semiannual), got " << aud5YPeriods);

    // AUD 2Y: should infer Quarterly (3M) fixed tenor
    Date endDate2Y = startDate + 2 * Years;
    ext::shared_ptr<VanillaSwap> aud2Y =
        MakeVanillaSwap(2 * Years, audIndex)
            .withFixedRate(0.03)
            .withEffectiveDate(startDate)
            .withTerminationDate(endDate2Y);
    Size aud2YPeriods = aud2Y->fixedSchedule().size() - 1;
    if (aud2YPeriods != 8)
        BOOST_FAIL("AUD 2Y swap via withTerminationDate: expected 8 "
                   "fixed periods (Quarterly), got " << aud2YPeriods);

    // AUD 4Y (boundary): should infer Semiannual (6M) fixed tenor
    Date endDate4Y = startDate + 4 * Years;
    ext::shared_ptr<VanillaSwap> aud4Y =
        MakeVanillaSwap(4 * Years, audIndex)
            .withFixedRate(0.03)
            .withEffectiveDate(startDate)
            .withTerminationDate(endDate4Y);
    Size aud4YPeriods = aud4Y->fixedSchedule().size() - 1;
    if (aud4YPeriods != 8)
        BOOST_FAIL("AUD 4Y swap via withTerminationDate: expected 8 "
                   "fixed periods (Semiannual), got " << aud4YPeriods);

    // AUD 3Y: should infer Quarterly (3M) fixed tenor
    Date endDate3Y = startDate + 3 * Years;
    ext::shared_ptr<VanillaSwap> aud3Y =
        MakeVanillaSwap(3 * Years, audIndex)
            .withFixedRate(0.03)
            .withEffectiveDate(startDate)
            .withTerminationDate(endDate3Y);
    Size aud3YPeriods = aud3Y->fixedSchedule().size() - 1;
    if (aud3YPeriods != 12)
        BOOST_FAIL("AUD 3Y swap via withTerminationDate: expected 12 "
                   "fixed periods (Quarterly), got " << aud3YPeriods);

    // GBP 10Y without withEffectiveDate (settlement-derived start date)
    Date endDateSettlement = today + 10 * Years;
    ext::shared_ptr<VanillaSwap> gbpNoEffDate =
        MakeVanillaSwap(10 * Years, gbpIndex)
            .withFixedRate(0.03)
            .withTerminationDate(endDateSettlement);
    Size gbpNoEffPeriods = gbpNoEffDate->fixedSchedule().size() - 1;
    if (gbpNoEffPeriods != 20)
        BOOST_FAIL("GBP 10Y without withEffectiveDate: expected 20 "
                   "fixed periods (Semiannual), got " << gbpNoEffPeriods);

    // withTerminationDate clears the constructor tenor, so the
    // date-based inference should use the 10Y span, not the 6M arg
    ext::shared_ptr<VanillaSwap> gbpMismatch =
        MakeVanillaSwap(6 * Months, gbpIndex)
            .withFixedRate(0.03)
            .withEffectiveDate(startDate)
            .withTerminationDate(endDate10Y);
    Size mismatchPeriods = gbpMismatch->fixedSchedule().size() - 1;
    if (mismatchPeriods != 20)
        BOOST_FAIL("GBP 10Y dates with 6M constructor tenor: expected 20 "
                   "fixed periods (Semiannual), got " << mismatchPeriods);

    // Explicit withFixedLegTenor should always take precedence
    ext::shared_ptr<VanillaSwap> gbpOverride =
        MakeVanillaSwap(10 * Years, gbpIndex)
            .withFixedRate(0.03)
            .withEffectiveDate(startDate)
            .withTerminationDate(endDate10Y)
            .withFixedLegTenor(3 * Months);
    Size overridePeriods = gbpOverride->fixedSchedule().size() - 1;
    if (overridePeriods != 40)
        BOOST_FAIL("GBP 10Y with explicit 3M fixed tenor: expected 40 "
                   "fixed periods (Quarterly), got " << overridePeriods);
}

BOOST_AUTO_TEST_CASE(testSettlementDaysEffectiveDateConflict) {
    BOOST_TEST_MESSAGE("Testing that MakeVanillaSwap rejects "
                       "settlementDays and effectiveDate together...");

    SavedSettings backup;
    Date today(15, January, 2026);
    Settings::instance().evaluationDate() = today;

    RelinkableHandle<YieldTermStructure> yts;
    yts.linkTo(flatRate(0.03, Actual365Fixed()));

    auto index = ext::make_shared<Euribor6M>(yts);
    Date effectiveDate(19, January, 2026);

    // settlementDays first, then effectiveDate
    BOOST_CHECK_EXCEPTION(
        ext::shared_ptr<VanillaSwap> swap =
            MakeVanillaSwap(5 * Years, index)
                .withFixedRate(0.03)
                .withSettlementDays(2)
                .withEffectiveDate(effectiveDate),
        Error,
        ExpectedErrorMessage("cannot set both"));

    // effectiveDate first, then settlementDays
    BOOST_CHECK_EXCEPTION(
        ext::shared_ptr<VanillaSwap> swap =
            MakeVanillaSwap(5 * Years, index)
                .withFixedRate(0.03)
                .withEffectiveDate(effectiveDate)
                .withSettlementDays(2),
        Error,
        ExpectedErrorMessage("cannot set both"));

    // withSettlementDays alone works
    ext::shared_ptr<VanillaSwap> swap1 =
        MakeVanillaSwap(5 * Years, index)
            .withFixedRate(0.03)
            .withSettlementDays(2);
    BOOST_CHECK(swap1->startDate() != Date());

    // withEffectiveDate alone works
    ext::shared_ptr<VanillaSwap> swap2 =
        MakeVanillaSwap(5 * Years, index)
            .withFixedRate(0.03)
            .withEffectiveDate(effectiveDate);
    BOOST_CHECK_EQUAL(swap2->startDate(), effectiveDate);

    // neither set (constructor defaults) works
    ext::shared_ptr<VanillaSwap> swap3 =
        MakeVanillaSwap(5 * Years, index)
            .withFixedRate(0.03);
    BOOST_CHECK(swap3->startDate() != Date());
}

BOOST_AUTO_TEST_CASE(testSpotDateUsesFixingCalendar) {
    BOOST_TEST_MESSAGE("Testing that MakeVanillaSwap derives the spot date "
                       "on the index fixing calendar...");

    // Regression test for issue #2546: when the index fixing calendar and the
    // float/payment calendar disagree (a non-deliverable IRS with a local
    // fixing calendar and a joint payment calendar), the spot date used to be
    // pre-adjusted on the payment calendar but then advanced by valueDate on
    // the fixing calendar, producing a start date one business day late.

    SavedSettings backup;

    RelinkableHandle<YieldTermStructure> yts;
    yts.linkTo(flatRate(0.03, Actual365Fixed()));

    Calendar fixingCalendar = Taiwan();
    Calendar paymentCalendar =
        JointCalendar(Taiwan(),
                      UnitedStates(UnitedStates::FederalReserve));

    Natural fixingDays = 2;
    auto index = ext::make_shared<IborIndex>(
        "Taibor3M", 3 * Months, fixingDays, TWDCurrency(),
        fixingCalendar, ModifiedFollowing, true, Actual365Fixed(), yts);

    // 19 January 2026 is the third Monday of January (Martin Luther King's
    // birthday): a US Federal Reserve holiday but a Taiwan business day, so
    // the fixing calendar and the joint payment calendar diverge here.
    Date today(19, January, 2026);
    Settings::instance().evaluationDate() = today;

    // The correct spot date is defined entirely by the index, i.e. the eval
    // date adjusted and advanced on the fixing calendar.
    Date refDate = fixingCalendar.adjust(today);
    Date expectedStart = index->valueDate(refDate);

    ext::shared_ptr<VanillaSwap> swap =
        MakeVanillaSwap(1 * Years, index)
            .withFixedRate(0.03)
            .withFixedLegTenor(1 * Years)
            .withFixedLegDayCount(Actual365Fixed())
            .withFloatingLegCalendar(paymentCalendar)
            .withFixedLegCalendar(paymentCalendar);

    if (swap->startDate() != expectedStart)
        BOOST_FAIL("MakeVanillaSwap spot date should be derived on the index "
                   "fixing calendar.\n"
                   "    expected: " << expectedStart << "\n"
                   "    obtained: " << swap->startDate());

    // Sanity check: the buggy path pre-adjusted on the joint calendar, which
    // would have rolled 19 January forward to 20 January before the 2-day
    // fixing advance, landing one business day late.
    Date buggyRef = paymentCalendar.adjust(today);
    Date buggyStart = index->valueDate(buggyRef);
    BOOST_CHECK(buggyStart != expectedStart);
}

BOOST_AUTO_TEST_CASE(testSpotDateFromNonBusinessEvaluationDate) {

    BOOST_TEST_MESSAGE("Testing that the swap spot date is calculated from "
                       "the actual evaluation date when the latter is not a "
                       "business day...");

    // Saturday
    Date today(20, June, 2026);
    Settings::instance().evaluationDate() = today;

    auto index = ext::make_shared<Euribor6M>();
    Calendar calendar = index->fixingCalendar();

    // settlement days are counted from the actual trade date,
    // not from the next business day
    Date expectedStart = calendar.advance(today, 2 * Days);

    ext::shared_ptr<VanillaSwap> swap =
        MakeVanillaSwap(5 * Years, index)
            .withFixedRate(0.03)
            .withSettlementDays(2);

    if (swap->startDate() != expectedStart)
        BOOST_FAIL("swap start date not calculated from the actual "
                   "evaluation date:\n"
                   "    expected: " << expectedStart << "\n"
                   "    obtained: " << swap->startDate());
}

BOOST_AUTO_TEST_CASE(testSettlementCalendar) {

    BOOST_TEST_MESSAGE("Testing that the swap spot date can be calculated "
                       "on an explicit settlement calendar...");

    // 3 July 2026 is a TARGET business day, but a US holiday
    // (Independence Day observed), so the settlement calendar and the
    // index fixing calendar diverge between here and the spot date.
    Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;

    auto index = ext::make_shared<Euribor6M>();
    Calendar settlementCalendar =
        JointCalendar(TARGET(), UnitedStates(UnitedStates::Settlement));

    Date expectedStart = settlementCalendar.advance(today, 2 * Days);

    ext::shared_ptr<VanillaSwap> swap =
        MakeVanillaSwap(5 * Years, index)
            .withFixedRate(0.03)
            .withSettlementDays(2)
            .withSettlementCalendar(settlementCalendar);

    if (swap->startDate() != expectedStart)
        BOOST_FAIL("swap start date not calculated on the settlement "
                   "calendar:\n"
                   "    expected: " << expectedStart << "\n"
                   "    obtained: " << swap->startDate());

    // sanity check: the two calendars must actually diverge here
    BOOST_CHECK(expectedStart !=
                index->fixingCalendar().advance(today, 2 * Days));
}

BOOST_AUTO_TEST_CASE(testZeroBpsFairRateAndSpread) {

    BOOST_TEST_MESSAGE(
        "Testing vanilla swap fair rate/spread calculation with zero BPS...");

    CommonVars vars;
    vars.nominal = 0.0;
    ext::shared_ptr<VanillaSwap> swap = vars.makeSwap(10, 0.0, 0.0);

    BOOST_CHECK(!swap->isExpired());
    BOOST_CHECK_EQUAL(swap->legBPS(0), 0.0);
    BOOST_CHECK_EQUAL(swap->legBPS(1), 0.0);

    BOOST_CHECK_EXCEPTION(
        swap->fairRate(), Error,
        ExpectedErrorMessage("result not available"));
    BOOST_CHECK_EXCEPTION(
        swap->fairSpread(), Error,
        ExpectedErrorMessage("result not available"));
}

BOOST_AUTO_TEST_CASE(testExpiredSwapFairRateAndSpread) {

    BOOST_TEST_MESSAGE(
        "Testing vanilla swap fair rate/spread for expired swap...");

    CommonVars vars;
    ext::shared_ptr<VanillaSwap> swap = vars.makeSwap(10, 0.0, 0.0);

    Settings::instance().evaluationDate() = vars.settlement + Period(20, Years);

    BOOST_CHECK(swap->isExpired());
    BOOST_CHECK_EXCEPTION(
        swap->fairRate(), Error,
        ExpectedErrorMessage("result not available"));
    BOOST_CHECK_EXCEPTION(
        swap->fairSpread(), Error,
        ExpectedErrorMessage("result not available"));
}


BOOST_AUTO_TEST_CASE(testCounterpartyAdjustedSwapExposure) {
    BOOST_TEST_MESSAGE("Testing the exposure of counterparty-adjusted swaps...");

    Date today(15, January, 2025);
    Settings::instance().evaluationDate() = today;
    DayCounter dc = Actual365Fixed();
    Handle<YieldTermStructure> curve(flatRate(today, 0.03, dc));
    Handle<DefaultProbabilityTermStructure> ctpty(
        ext::make_shared<FlatHazardRate>(today, 0.02, dc));
    const Real recovery = 0.4;
    auto index = ext::make_shared<Euribor6M>(curve);
    auto riskFree = ext::make_shared<DiscountingSwapEngine>(curve);
    // the investor is default-free, so there's no DVA
    auto cvaEngine = ext::make_shared<CounterpartyAdjSwapEngine>(curve, 0.20, ctpty, recovery);

    auto makeSwap = [&](Rate fixedRate, Swap::Type type) {
        ext::shared_ptr<VanillaSwap> swap = MakeVanillaSwap(10 * Years, index, fixedRate)
            .withNominal(10000.0)
            .withType(type);
        return swap;
    };
    // credit adjustment: risk-free value minus risky value
    auto cva = [&](const ext::shared_ptr<VanillaSwap>& swap) {
        swap->setPricingEngine(riskFree);
        Real riskFreeValue = swap->NPV();
        swap->setPricingEngine(cvaEngine);
        return riskFreeValue - swap->NPV();
    };

    // The exposure at each date is an option on the remaining swap struck
    // at the contract rate. By put-call parity, the difference between the
    // adjustments of a payer and a receiver swap at the same rate is the
    // loss given default times the default-weighted forward values of the
    // remaining payer swap. This used to fail, since the options were
    // struck at the fair rate whatever the contract rate.
    for (Rate fixedRate : {0.005, 0.03, 0.06}) {
        auto payer = makeSwap(fixedRate, Swap::Payer);
        auto receiver = makeSwap(fixedRate, Swap::Receiver);
        Real calculated = cva(payer) - cva(receiver);

        // until the first payment, the exposure is the current value
        payer->setPricingEngine(riskFree);
        Date firstPayment = payer->fixedLeg().front()->date();
        Real expected = (1.0 - recovery) * payer->NPV() *
                        ctpty->defaultProbability(today, firstPayment);
        Date end = payer->fixedLeg().back()->date();
        Date start = firstPayment;
        for (Size i = 1; i < payer->fixedLeg().size(); ++i) {
            Date payDate = payer->fixedLeg()[i]->date();
            ext::shared_ptr<VanillaSwap> forward =
                MakeVanillaSwap(Period(end.serialNumber() - start.serialNumber(), Days), index,
                                fixedRate)
                    .withType(Swap::Payer)
                    .withNominal(10000.0)
                    .withEffectiveDate(start)
                    .withTerminationDate(end);
            forward->setPricingEngine(riskFree);
            expected += (1.0 - recovery) * forward->NPV() *
                        ctpty->defaultProbability(start, payDate);
            start = payDate;
        }

        if (std::fabs(calculated - expected) > 1.0e-8)
            BOOST_ERROR("failed to verify put-call parity of the exposure:"
                        << "\n    fixed rate:             " << io::rate(fixedRate)
                        << "\n    payer - receiver CVA:   " << calculated
                        << "\n    expected:               " << expected);
    }

    // the exposure of a payer swap decreases as its fixed rate increases
    Real previous = QL_MAX_REAL;
    for (Rate fixedRate : {0.005, 0.015, 0.03, 0.045, 0.06}) {
        Real current = cva(makeSwap(fixedRate, Swap::Payer));
        if (current >= previous)
            BOOST_ERROR("credit adjustment not decreasing with the fixed rate:"
                        << "\n    fixed rate:  " << io::rate(fixedRate)
                        << "\n    adjustment:  " << current
                        << "\n    previous:    " << previous);
        previous = current;
    }

    // the risky fair rate is still the at-the-money approximation, and
    // doesn't depend on the contract rate
    auto lowRate = makeSwap(0.005, Swap::Payer);
    auto highRate = makeSwap(0.06, Swap::Payer);
    lowRate->setPricingEngine(cvaEngine);
    highRate->setPricingEngine(cvaEngine);
    QL_CHECK_CLOSE(lowRate->fairRate(), highRate->fairRate(), 1.0e-10);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
