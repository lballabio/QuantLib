/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2005, 2007 StatPro Italia srl
 Copyright (C) 2016 Klaus Spanderen
 Copyright (C) 2021, 2022 Ralf Konrad Eckel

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
#include <ql/cashflows/coupon.hpp>
#include <ql/cashflows/iborcoupon.hpp>
#include <ql/exercise.hpp>
#include <ql/indexes/ibor/eonia.hpp>
#include <ql/indexes/ibor/euribor.hpp>
#include <ql/instruments/makevanillaswap.hpp>
#include <ql/instruments/overnightindexedswap.hpp>
#include <ql/instruments/swaption.hpp>
#include <ql/models/shortrate/onefactormodels/hullwhite.hpp>
#include <ql/models/shortrate/twofactormodels/g2.hpp>
#include <ql/pricingengines/swap/discountingswapengine.hpp>
#include <ql/pricingengines/swaption/fdg2swaptionengine.hpp>
#include <ql/pricingengines/swaption/fdhullwhiteswaptionengine.hpp>
#include <ql/pricingengines/swaption/g2swaptionengine.hpp>
#include <ql/pricingengines/swaption/treeswaptionengine.hpp>
#include <ql/shared_ptr.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/time/calendars/target.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <ql/time/daycounters/thirty360.hpp>
#include <ql/time/schedule.hpp>


using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(BermudanSwaptionTests)

struct CommonVars {
    // global data
    Date today, settlement;
    Calendar calendar;

    // underlying swap parameters
    Integer startYears, length;
    Swap::Type type;
    Real nominal;
    BusinessDayConvention fixedConvention, floatingConvention;
    Frequency fixedFrequency, floatingFrequency;
    DayCounter fixedDayCount;
    ext::shared_ptr<IborIndex> index;
    Natural settlementDays;

    RelinkableHandle<YieldTermStructure> termStructure;

    // setup
    CommonVars() {
        startYears = 1;
        length = 5;
        type = Swap::Payer;
        nominal = 1000.0;
        settlementDays = 2;
        fixedConvention = Unadjusted;
        floatingConvention = ModifiedFollowing;
        fixedFrequency = Annual;
        floatingFrequency = Semiannual;
        fixedDayCount = Thirty360(Thirty360::BondBasis);
        index = ext::shared_ptr<IborIndex>(new Euribor6M(termStructure));
        calendar = index->fixingCalendar();
        today = calendar.adjust(Date::todaysDate());
        settlement = calendar.advance(today,settlementDays,Days);
    }

    // utilities
    ext::shared_ptr<VanillaSwap> makeSwap(Rate fixedRate) const {
        Date start = calendar.advance(settlement, startYears, Years);
        Date maturity = calendar.advance(start, length, Years);
        Schedule fixedSchedule(start, maturity,
                               Period(fixedFrequency),
                               calendar,
                               fixedConvention,
                               fixedConvention,
                               DateGeneration::Forward, false);
        Schedule floatSchedule(start, maturity,
                               Period(floatingFrequency),
                               calendar,
                               floatingConvention,
                               floatingConvention,
                               DateGeneration::Forward, false);
        ext::shared_ptr<VanillaSwap> swap(
                      new VanillaSwap(type, nominal,
                                      fixedSchedule, fixedRate, fixedDayCount,
                                      floatSchedule, index, 0.0,
                                      index->dayCounter()));
        swap->setPricingEngine(ext::shared_ptr<PricingEngine>(
                                   new DiscountingSwapEngine(termStructure)));
        return swap;
    }
};


BOOST_AUTO_TEST_CASE(testCachedValues) {

    BOOST_TEST_MESSAGE(
        "Testing Bermudan swaption with HW model against cached values...");

    bool usingAtParCoupons = IborCoupon::Settings::instance().usingAtParCoupons();

    CommonVars vars;

    vars.today = Date(15, February, 2002);

    Settings::instance().evaluationDate() = vars.today;

    vars.settlement = Date(19, February, 2002);
    // flat yield term structure impling 1x5 swap at 5%
    vars.termStructure.linkTo(flatRate(vars.settlement,
                                          0.04875825,
                                          Actual365Fixed()));

    Rate atmRate = vars.makeSwap(0.0)->fairRate();

    ext::shared_ptr<VanillaSwap> itmSwap = vars.makeSwap(0.8*atmRate);
    ext::shared_ptr<VanillaSwap> atmSwap = vars.makeSwap(atmRate);
    ext::shared_ptr<VanillaSwap> otmSwap = vars.makeSwap(1.2*atmRate);

    Real a = 0.048696, sigma = 0.0058904;
    auto model = ext::make_shared<HullWhite>(vars.termStructure,
                                                     a, sigma);
    std::vector<Date> exerciseDates;
    const Leg& leg = atmSwap->fixedLeg();
    for (const auto& i : leg) {
        ext::shared_ptr<Coupon> coupon = coupon_cast(i);
        exerciseDates.push_back(coupon->accrualStartDate());
    }
    ext::shared_ptr<Exercise> exercise(new BermudanExercise(exerciseDates));

    ext::shared_ptr<PricingEngine> treeEngine(
                                            new TreeSwaptionEngine(model, 50));
    ext::shared_ptr<PricingEngine> fdmEngine(
                                         new FdHullWhiteSwaptionEngine(model));

    Real itmValue,    atmValue,    otmValue;
    Real itmValueFdm, atmValueFdm, otmValueFdm;
    if (!usingAtParCoupons) {
        itmValue    = 42.2402,    atmValue = 12.9032,    otmValue = 2.49758;
        itmValueFdm = 42.2111, atmValueFdm = 12.8879, otmValueFdm = 2.44443;
    } else {
        itmValue    = 42.2460,    atmValue = 12.9069,    otmValue = 2.4985;
        itmValueFdm = 42.2091, atmValueFdm = 12.8864, otmValueFdm = 2.4437;
    }

    Real tolerance = 1.0e-4;

    Swaption swaption(itmSwap, exercise);
    swaption.setPricingEngine(treeEngine);
    if (std::fabs(swaption.NPV()-itmValue) > tolerance)
        BOOST_ERROR("failed to reproduce cached in-the-money swaption value:\n"
                    << "calculated: " << swaption.NPV() << "\n"
                    << "expected:   " << itmValue);
    swaption.setPricingEngine(fdmEngine);
    if (std::fabs(swaption.NPV()-itmValueFdm) > tolerance)
        BOOST_ERROR("failed to reproduce cached in-the-money swaption value:\n"
                    << "calculated: " << swaption.NPV() << "\n"
                    << "expected:   " << itmValueFdm);

    swaption = Swaption(atmSwap, exercise);
    swaption.setPricingEngine(treeEngine);
    if (std::fabs(swaption.NPV()-atmValue) > tolerance)
        BOOST_ERROR("failed to reproduce cached at-the-money swaption value:\n"
                    << "calculated: " << swaption.NPV() << "\n"
                    << "expected:   " << atmValue);

    swaption.setPricingEngine(fdmEngine);
    if (std::fabs(swaption.NPV()-atmValueFdm) > tolerance)
        BOOST_ERROR("failed to reproduce cached at-the-money swaption value:\n"
                    << "calculated: " << swaption.NPV() << "\n"
                    << "expected:   " << atmValueFdm);

    swaption = Swaption(otmSwap, exercise);
    swaption.setPricingEngine(treeEngine);
    if (std::fabs(swaption.NPV()-otmValue) > tolerance)
        BOOST_ERROR("failed to reproduce cached out-of-the-money "
                    << "swaption value:\n"
                    << "calculated: " << swaption.NPV() << "\n"
                    << "expected:   " << otmValue);

    swaption.setPricingEngine(fdmEngine);
    if (std::fabs(swaption.NPV()-otmValueFdm) > tolerance)
        BOOST_ERROR("failed to reproduce cached out-of-the-money "
                    << "swaption value:\n"
                    << "calculated: " << swaption.NPV() << "\n"
                    << "expected:   " << otmValueFdm);


    for (auto& exerciseDate : exerciseDates)
        exerciseDate = vars.calendar.adjust(exerciseDate - 10);
    exercise =
        ext::shared_ptr<Exercise>(new BermudanExercise(exerciseDates));

    if (!usingAtParCoupons) {
        itmValue = 42.1791; atmValue = 12.7699; otmValue = 2.4368;
    } else {
        itmValue = 42.1849; atmValue = 12.7736; otmValue = 2.4379;
    }

    swaption = Swaption(itmSwap, exercise);
    swaption.setPricingEngine(treeEngine);
    if (std::fabs(swaption.NPV()-itmValue) > tolerance)
        BOOST_ERROR("failed to reproduce cached in-the-money swaption value:\n"
                    << "calculated: " << swaption.NPV() << "\n"
                    << "expected:   " << itmValue);
    swaption = Swaption(atmSwap, exercise);
    swaption.setPricingEngine(treeEngine);
    if (std::fabs(swaption.NPV()-atmValue) > tolerance)
        BOOST_ERROR("failed to reproduce cached at-the-money swaption value:\n"
                    << "calculated: " << swaption.NPV() << "\n"
                    << "expected:   " << atmValue);
    swaption = Swaption(otmSwap, exercise);
    swaption.setPricingEngine(treeEngine);
    if (std::fabs(swaption.NPV()-otmValue) > tolerance)
        BOOST_ERROR("failed to reproduce cached out-of-the-money "
                    << "swaption value:\n"
                    << "calculated: " << swaption.NPV() << "\n"
                    << "expected:   " << otmValue);
}

BOOST_AUTO_TEST_CASE(testCachedG2Values) {
    BOOST_TEST_MESSAGE(
        "Testing Bermudan swaption with G2 model against cached values...");

    bool usingAtParCoupons = IborCoupon::Settings::instance().usingAtParCoupons();

    CommonVars vars;

    vars.today = Date(15, September, 2016);
    Settings::instance().evaluationDate() = vars.today;
    vars.settlement = Date(19, September, 2016);

    // flat yield term structure impling 1x5 swap at 5%
    vars.termStructure.linkTo(flatRate(vars.settlement,
                                          0.04875825,
                                          Actual365Fixed()));

    const Rate atmRate = vars.makeSwap(0.0)->fairRate();
    std::vector<ext::shared_ptr<Swaption> > swaptions;
    for (Real s=0.5; s<1.51; s+=0.25) {
        const ext::shared_ptr<VanillaSwap> swap(vars.makeSwap(s*atmRate));

        std::vector<Date> exerciseDates;
        for (const auto& i : swap->fixedLeg()) {
            exerciseDates.push_back(coupon_cast(i)->accrualStartDate());
        }

        swaptions.push_back(ext::make_shared<Swaption>(swap,
            ext::make_shared<BermudanExercise>(exerciseDates)));
    }

    const Real a=0.1, sigma=0.01, b=0.2, eta=0.013, rho=-0.5;

    const auto g2Model = ext::make_shared<G2>(
        vars.termStructure, a, sigma, b, eta, rho);
    const ext::shared_ptr<PricingEngine> fdmEngine(
        ext::make_shared<FdG2SwaptionEngine>(g2Model, 50, 75, 75, 0, 1e-3));
    const ext::shared_ptr<PricingEngine> treeEngine(
        ext::make_shared<TreeSwaptionEngine>(g2Model, 50));

    Real expectedFdm[5], expectedTree[5];
    if (!usingAtParCoupons) {
        Real tmpExpectedFdm[]  = { 103.231, 54.6519, 20.0475, 5.26941, 1.07097 };
        Real tmpExpectedTree[] = { 103.245, 54.6685, 20.1656, 5.43999, 1.12702 };
        std::copy(tmpExpectedFdm,  tmpExpectedFdm + 5,  expectedFdm);
        std::copy(tmpExpectedTree, tmpExpectedTree + 5, expectedTree);
    } else {
        Real tmpExpectedFdm[]  = { 103.227, 54.6502, 20.0469, 5.26924, 1.07093 };
        Real tmpExpectedTree[] = { 103.248, 54.6726, 20.1685, 5.44118, 1.12737 };
        std::copy(tmpExpectedFdm,  tmpExpectedFdm + 5,  expectedFdm);
        std::copy(tmpExpectedTree, tmpExpectedTree + 5, expectedTree);
    }

    const Real tol = 0.005;
    for (Size i=0; i < swaptions.size(); ++i) {
        swaptions[i]->setPricingEngine(fdmEngine);
        const Real calculatedFdm = swaptions[i]->NPV();

        if (std::fabs(calculatedFdm - expectedFdm[i]) > tol) {
            BOOST_ERROR("failed to reproduce cached G2 FDM swaption value:\n"
                        << "calculated: " << calculatedFdm << "\n"
                        << "expected:   " << expectedFdm[i]);
        }

        swaptions[i]->setPricingEngine(treeEngine);
        const Real calculatedTree = swaptions[i]->NPV();

        if (std::fabs(calculatedTree - expectedTree[i]) > tol) {
            BOOST_ERROR("failed to reproduce cached G2 Tree swaption value:\n"
                        << "calculated: " << calculatedTree << "\n"
                        << "expected:   " << expectedTree[i]);
        }
    }
}

BOOST_AUTO_TEST_CASE(testG2SwaptionEngineCashSettlement) {
    BOOST_TEST_MESSAGE(
        "Testing G2SwaptionEngine with cash-settled (CollateralizedCashPrice) swaptions...");

    CommonVars vars;

    vars.today = Date(15, September, 2016);
    Settings::instance().evaluationDate() = vars.today;
    vars.settlement = Date(19, September, 2016);

    vars.termStructure.linkTo(flatRate(vars.settlement, 0.04875825, Actual365Fixed()));

    const Rate atmRate = vars.makeSwap(0.0)->fairRate();
    const ext::shared_ptr<VanillaSwap> swap = vars.makeSwap(atmRate);
    const ext::shared_ptr<Exercise> exercise =
        ext::make_shared<EuropeanExercise>(swap->fixedSchedule().startDate());
    const Real a = 0.1, sigma = 0.01, b = 0.2, eta = 0.013, rho = -0.5;
    const auto g2Model = ext::make_shared<G2>(vars.termStructure, a, sigma, b, eta, rho);
    const ext::shared_ptr<PricingEngine> engine(
        ext::make_shared<G2SwaptionEngine>(g2Model, 6.0, 16));

    // G2SwaptionEngine prices a European swaption analytically from the
    // underlying swap's payment schedule (the fixed payment dates and the
    // spread-corrected fixed rate). A Physical and a
    // Cash+CollateralizedCashPrice settled swaption on the same underlying
    // swap have, by definition, the same exercise payoff (the only
    // difference is whether the swap is physically entered into or
    // cash-settled after exercise), so the engine must accept and
    // correctly price both.
    const auto physical =
        ext::make_shared<Swaption>(swap, exercise, Settlement::Physical,
                                    Settlement::PhysicalOTC);
    physical->setPricingEngine(engine);
    const Real physicalNPV = physical->NPV();

    // Guard against a vacuous pass: the physically settled swaption is the
    // reference for the comparison below, so unless its NPV is comfortably
    // positive the equality check would not be exercising the
    // CollateralizedCashPrice acceptance at all.
    BOOST_REQUIRE(physicalNPV > 1.0e-4);

    const auto cashSettled =
        ext::make_shared<Swaption>(swap, exercise, Settlement::Cash,
                                    Settlement::CollateralizedCashPrice);
    cashSettled->setPricingEngine(engine);
    const Real cashSettledNPV = cashSettled->NPV();

    if (std::fabs(cashSettledNPV - physicalNPV) > 1.0e-10) {
        BOOST_ERROR(
            "G2SwaptionEngine should price a Cash+CollateralizedCashPrice "
            "swaption identically to the same swaption settled Physically:\n"
            << "physical NPV:      " << physicalNPV << "\n"
            << "cash-settled NPV:  " << cashSettledNPV);
    }

    // the one settlement convention the engine genuinely cannot price
    // (it has no annuity-based cash-settlement formula) must still be
    // rejected.
    const auto parYieldCurveSettled =
        ext::make_shared<Swaption>(swap, exercise, Settlement::Cash,
                                    Settlement::ParYieldCurve);
    parYieldCurveSettled->setPricingEngine(engine);
    BOOST_CHECK_EXCEPTION(parYieldCurveSettled->NPV(), Error,
        ExpectedErrorMessage("cash settled (ParYieldCurve) swaptions not priced with G2SwaptionEngine"));
}

BOOST_AUTO_TEST_CASE(testG2SwaptionEngineExerciseAfterSwapStart) {
    BOOST_TEST_MESSAGE(
        "Testing G2SwaptionEngine with exercise after the start of the underlying swap...");

    Date today(15, January, 2025);
    Settings::instance().evaluationDate() = today;
    Calendar calendar = TARGET();
    DayCounter dc = Actual365Fixed();
    RelinkableHandle<YieldTermStructure> curve(flatRate(today, 0.03, dc));
    auto index = ext::make_shared<Euribor6M>(curve);
    auto model = ext::make_shared<G2>(curve, 0.05, 0.01, 0.10, 0.008, -0.75);
    auto analytic = ext::make_shared<G2SwaptionEngine>(model, 6.0, 64);
    auto fdm = ext::make_shared<FdG2SwaptionEngine>(model, 200, 60, 60);

    Date start = calendar.advance(today, 1, Years);
    Date end = start + 5 * Years;

    Schedule fixedSchedule(start, end, 1 * Years, calendar, ModifiedFollowing,
                           ModifiedFollowing, DateGeneration::Forward, false);
    Schedule floatSchedule(start, end, 6 * Months, calendar, ModifiedFollowing,
                           ModifiedFollowing, DateGeneration::Forward, false);

    // the swap made of the coupons starting on or after the given date
    auto makeSwap = [&](const Date& from) {
        std::vector<Date> fixedDates, floatDates;
        for (const Date& d : fixedSchedule.dates())
            if (d >= from)
                fixedDates.push_back(d);
        for (const Date& d : floatSchedule.dates())
            if (d >= from)
                floatDates.push_back(d);
        return ext::make_shared<VanillaSwap>(
            Swap::Payer, 10000.0, Schedule(fixedDates, calendar, Unadjusted), 0.03,
            Thirty360(Thirty360::BondBasis), Schedule(floatDates, calendar, Unadjusted), index,
            0.0, index->dayCounter());
    };

    auto swap = makeSwap(start);

    for (Size k : {1, 3}) {
        // exercise a week before the k-th fixed coupon starts
        Date exerciseDate = fixedSchedule[k] - 7;
        auto exercise = ext::make_shared<EuropeanExercise>(exerciseDate);

        Swaption swaption(swap, exercise);
        swaption.setPricingEngine(analytic);
        Real calculated = swaption.NPV();

        // the same as a swaption on the swap remaining at exercise...
        Swaption remaining(makeSwap(fixedSchedule[k]), exercise);
        remaining.setPricingEngine(analytic);
        Real expected = remaining.NPV();
        if (std::fabs(calculated - expected) > 1.0e-8)
            BOOST_ERROR("failed to price only the swap remaining at exercise:"
                        << "\n    exercise date: " << exerciseDate
                        << "\n    calculated:    " << calculated
                        << "\n    expected:      " << expected);

        // ...and close to the finite-difference engine, which already
        // takes the exercise date into account
        swaption.setPricingEngine(fdm);
        Real fdmValue = swaption.NPV();
        if (std::fabs(calculated - fdmValue) > 0.01 * fdmValue)
            BOOST_ERROR("failed to reproduce finite-difference value:"
                        << "\n    exercise date: " << exerciseDate
                        << "\n    calculated:    " << calculated
                        << "\n    finite diff.:  " << fdmValue);
    }

    // if the swap has already started, the engine used to fail with a
    // negative time; it must now price the remaining swap
    Date seasonedToday = start + 3 * Months;
    Settings::instance().evaluationDate() = seasonedToday;
    curve.linkTo(flatRate(seasonedToday, 0.03, dc));
    for (const auto& cf : swap->floatingLeg()) {
        auto coupon = ext::dynamic_pointer_cast<IborCoupon>(cf);
        if (coupon->fixingDate() < seasonedToday)
            index->addFixing(coupon->fixingDate(), 0.03);
    }
    Date exerciseDate = fixedSchedule[2] - 7;
    Swaption seasoned(swap, ext::make_shared<EuropeanExercise>(exerciseDate));
    seasoned.setPricingEngine(analytic);
    Real seasonedValue = seasoned.NPV();
    Swaption seasonedRemaining(makeSwap(fixedSchedule[2]),
                               ext::make_shared<EuropeanExercise>(exerciseDate));
    seasonedRemaining.setPricingEngine(analytic);
    QL_CHECK_CLOSE(seasonedValue, seasonedRemaining.NPV(), 1.0e-8);

    // no coupon left after exercise
    Swaption late(swap, ext::make_shared<EuropeanExercise>(fixedSchedule.dates().back() - 7));
    late.setPricingEngine(analytic);
    BOOST_CHECK_EXCEPTION(late.NPV(), Error,
        ExpectedErrorMessage("no fixed coupon starts on or after the exercise date"));

    // Bermudan exercise is not supported
    std::vector<Date> dates = {fixedSchedule[1] - 7, fixedSchedule[2] - 7};
    Swaption bermudan(swap, ext::make_shared<BermudanExercise>(dates));
    bermudan.setPricingEngine(analytic);
    BOOST_CHECK_EXCEPTION(bermudan.NPV(), Error,
        ExpectedErrorMessage("G2SwaptionEngine only prices European swaptions"));
}

BOOST_AUTO_TEST_CASE(testG2SwaptionEngineFixedLegAccruals) {
    BOOST_TEST_MESSAGE(
        "Testing that G2SwaptionEngine uses the accruals of the fixed leg...");

    Date today(15, January, 2025);
    Settings::instance().evaluationDate() = today;
    Calendar calendar = TARGET();
    // the curve day counter differs from the one of the fixed leg
    DayCounter dc = Actual360();
    Handle<YieldTermStructure> curve(flatRate(today, 0.03, dc));
    auto index = ext::make_shared<Euribor6M>(curve);
    auto model = ext::make_shared<G2>(curve, 0.05, 0.01, 0.10, 0.008, -0.75);
    auto analytic = ext::make_shared<G2SwaptionEngine>(model, 6.0, 64);
    auto fdm = ext::make_shared<FdG2SwaptionEngine>(model, 200, 60, 60);
    auto swapEngine = ext::make_shared<DiscountingSwapEngine>(curve);

    for (Integer expiry : {1, 5}) {
        Date start = calendar.advance(today, expiry, Years);
        Schedule fixedSchedule(start, start + 5 * Years, 1 * Years, calendar,
                               ModifiedFollowing, ModifiedFollowing,
                               DateGeneration::Forward, false);
        Schedule floatSchedule(start, start + 5 * Years, 6 * Months, calendar,
                               ModifiedFollowing, ModifiedFollowing,
                               DateGeneration::Forward, false);
        auto exercise =
            ext::make_shared<EuropeanExercise>(calendar.advance(start, -2, Days));

        for (Rate strike : {0.02, 0.03, 0.04}) {
            Real value[2];
            Size i = 0;
            for (auto type : {Swap::Payer, Swap::Receiver}) {
                auto swap = ext::make_shared<VanillaSwap>(
                    type, 10000.0, fixedSchedule, strike, Thirty360(Thirty360::BondBasis),
                    floatSchedule, index, 0.0, index->dayCounter());
                Swaption swaption(swap, exercise);
                swaption.setPricingEngine(analytic);
                value[i++] = swaption.NPV();

                // close to the finite-difference engine (out of the money,
                // the grid error of the latter is too large for a tight check)
                if (strike != 0.03)
                    continue;
                Real calculated = swaption.NPV();
                swaption.setPricingEngine(fdm);
                Real expected = swaption.NPV();
                if (std::fabs(calculated - expected) > 0.01 * expected)
                    BOOST_ERROR("failed to reproduce finite-difference value:"
                                << "\n    expiry:       " << expiry << "y"
                                << "\n    strike:       " << strike
                                << "\n    type:         " << type
                                << "\n    calculated:   " << calculated
                                << "\n    finite diff.: " << expected);
            }

            // put-call parity: payer minus receiver is the forward payer swap
            auto payerSwap = ext::make_shared<VanillaSwap>(
                Swap::Payer, 10000.0, fixedSchedule, strike, Thirty360(Thirty360::BondBasis),
                floatSchedule, index, 0.0, index->dayCounter());
            payerSwap->setPricingEngine(swapEngine);
            Real swapValue = payerSwap->NPV();
            if (std::fabs(value[0] - value[1] - swapValue) > 1.0e-4)
                BOOST_ERROR("failed to verify put-call parity:"
                            << "\n    expiry:            " << expiry << "y"
                            << "\n    strike:            " << strike
                            << "\n    payer - receiver:  " << value[0] - value[1]
                            << "\n    forward swap:      " << swapValue);
        }
    }
}

BOOST_AUTO_TEST_CASE(testFdSwaptionEnginesCashSettlement) {
    BOOST_TEST_MESSAGE(
        "Testing finite-difference swaption engines with cash-settled "
        "(CollateralizedCashPrice) swaptions...");

    CommonVars vars;

    vars.today = Date(15, September, 2016);
    Settings::instance().evaluationDate() = vars.today;
    vars.settlement = Date(19, September, 2016);

    vars.termStructure.linkTo(flatRate(vars.settlement, 0.04875825, Actual365Fixed()));

    const Rate atmRate = vars.makeSwap(0.0)->fairRate();
    const ext::shared_ptr<VanillaSwap> swap = vars.makeSwap(atmRate);
    const ext::shared_ptr<Exercise> exercise =
        ext::make_shared<EuropeanExercise>(swap->fixedSchedule().startDate());

    // Both finite-difference engines value a European swaption with an
    // inner-value calculator (FdmAffineModelSwapInnerValue) that replicates
    // the exercise payoff from the underlying swap's own cashflows -- the
    // same physical-style payoff a Physical and a Cash+CollateralizedCashPrice
    // settled swaption share by definition. Previously, neither engine
    // validated settlementType/settlementMethod at all, so a Cash+ParYieldCurve
    // swaption (whose payoff genuinely differs -- an annuity-based formula
    // this approach doesn't implement) was silently priced as if it were
    // physically exercised instead of being rejected. The test below checks
    // that Physical and Cash+CollateralizedCashPrice settlement still price
    // identically (both using the physical-style payoff), and that
    // Cash+ParYieldCurve is now rejected.
    struct EngineCase {
        const char* name;
        ext::shared_ptr<PricingEngine> engine;
    };

    const Real a = 0.048696, sigma = 0.0058904, b = 0.2, eta = 0.013, rho = -0.5;
    const auto hwModel = ext::make_shared<HullWhite>(vars.termStructure, a, sigma);
    const auto g2Model = ext::make_shared<G2>(vars.termStructure, a, sigma, b, eta, rho);

    std::vector<EngineCase> cases = {
        {"FdHullWhiteSwaptionEngine",
         ext::make_shared<FdHullWhiteSwaptionEngine>(hwModel)},
        {"FdG2SwaptionEngine", ext::make_shared<FdG2SwaptionEngine>(g2Model)}};

    for (const auto& c : cases) {
        const auto physical =
            ext::make_shared<Swaption>(swap, exercise, Settlement::Physical,
                                        Settlement::PhysicalOTC);
        physical->setPricingEngine(c.engine);
        const Real physicalNPV = physical->NPV();

        // Guard against a vacuous pass: the physically settled swaption is
        // the reference for the comparison below, so unless its NPV is
        // comfortably positive the equality check would not be exercising
        // the CollateralizedCashPrice acceptance at all.
        BOOST_REQUIRE(physicalNPV > 1.0e-4);

        const auto cashSettled =
            ext::make_shared<Swaption>(swap, exercise, Settlement::Cash,
                                        Settlement::CollateralizedCashPrice);
        cashSettled->setPricingEngine(c.engine);
        const Real cashSettledNPV = cashSettled->NPV();

        if (std::fabs(cashSettledNPV - physicalNPV) > 1.0e-8) {
            BOOST_ERROR(
                c.name << " should price a Cash+CollateralizedCashPrice "
                "swaption identically to the same swaption settled "
                "Physically:\n"
                << "physical NPV:      " << physicalNPV << "\n"
                << "cash-settled NPV:  " << cashSettledNPV);
        }

        const auto parYieldCurveSettled =
            ext::make_shared<Swaption>(swap, exercise, Settlement::Cash,
                                        Settlement::ParYieldCurve);
        parYieldCurveSettled->setPricingEngine(c.engine);
        BOOST_CHECK_EXCEPTION(parYieldCurveSettled->NPV(), Error,
            ExpectedErrorMessage("cash settled (ParYieldCurve) swaptions not priced"));
    }
}


BOOST_AUTO_TEST_CASE(testTreeEngineTimeSnapping) {
    BOOST_TEST_MESSAGE("Testing snap of exercise dates for discretized swaption...");

    Date today = Date(8, Jul, 2021);
    Settings::instance().evaluationDate() = today;

    RelinkableHandle<YieldTermStructure> termStructure;
    termStructure.linkTo(ext::make_shared<FlatForward>(today, 0.02, Actual365Fixed()));
    auto index = ext::make_shared<Euribor3M>(termStructure);

    auto makeBermudanSwaption = [&index](Date callDate) {
        auto effectiveDate = Date(15, May, 2025);
        ext::shared_ptr<VanillaSwap> swap = MakeVanillaSwap(Period(10, Years), index)
                                                .withFixedRate(0.05)
                                                .withEffectiveDate(effectiveDate)
                                                .withNominal(10000.00)
                                                .withType(Swap::Type::Payer);

        std::vector<Date> exerciseDates{effectiveDate, callDate};
        auto bermudanExercise = ext::make_shared<BermudanExercise>(exerciseDates);
        auto bermudanSwaption = ext::make_shared<Swaption>(swap, bermudanExercise);

        return bermudanSwaption;
    };

    int intervalOfDaysToTest = 10;

    for (int i = -intervalOfDaysToTest; i < intervalOfDaysToTest + 1; i++) {
        static auto initialCallDate = Date(15, May, 2030);
        static auto calendar = index->fixingCalendar();

        auto callDate = initialCallDate + i * Days;
        if (calendar.isBusinessDay(callDate)) {

            auto bermudanSwaption = makeBermudanSwaption(callDate);

            auto model = ext::make_shared<HullWhite>(termStructure);

            bermudanSwaption->setPricingEngine(ext::make_shared<FdHullWhiteSwaptionEngine>(model));
            auto npvFD = bermudanSwaption->NPV();

            constexpr auto timesteps = 14 * 4 * 4;

            bermudanSwaption->setPricingEngine(
                ext::make_shared<TreeSwaptionEngine>(model, timesteps));
            auto npvTree = bermudanSwaption->NPV();

            auto npvDiff = npvTree - npvFD;

            static auto tolerance = 1.0;
            if (std::abs(npvTree - npvFD) > tolerance) {
                BOOST_ERROR(std::fixed << std::setprecision(2) << std::setw(5) << "At "
                                       << io::iso_date(callDate)
                                       << ": The difference between the npv of the FD and the tree "
                                          "engine is expected to be smaller than "
                                       << tolerance << " but was " << npvDiff << ". (FD: " << npvFD
                                       << ", tree: " << npvTree << ")");
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testBermudanOISSwaptionWithHW) {

    BOOST_TEST_MESSAGE(
        "Testing Bermudan swaption with OIS underlying and HW model...");

    CommonVars vars;

    vars.today = Date(15, February, 2002);
    Settings::instance().evaluationDate() = vars.today;
    vars.settlement = Date(19, February, 2002);

    vars.termStructure.linkTo(flatRate(vars.settlement,
                                       0.04875825,
                                       Actual365Fixed()));

    // Build OIS with same economics as the VanillaSwap test
    auto overnightIndex = ext::make_shared<Eonia>(vars.termStructure);

    Date start = vars.calendar.advance(vars.settlement, vars.startYears, Years);
    Date maturity = vars.calendar.advance(start, vars.length, Years);

    Schedule fixedSchedule(start, maturity,
                           Period(vars.fixedFrequency),
                           vars.calendar,
                           vars.fixedConvention,
                           vars.fixedConvention,
                           DateGeneration::Forward, false);
    Schedule overnightSchedule(start, maturity,
                               Period(vars.floatingFrequency),
                               vars.calendar,
                               vars.floatingConvention,
                               vars.floatingConvention,
                               DateGeneration::Forward, false);

    // Under a flat single curve, the VanillaSwap ATM rate equals the OIS ATM rate
    Rate atmRate = vars.makeSwap(0.0)->fairRate();

    auto makeOIS = [&](Rate fixedRate) {
        auto ois = ext::make_shared<OvernightIndexedSwap>(
            vars.type, vars.nominal,
            fixedSchedule, fixedRate, vars.fixedDayCount,
            overnightSchedule, overnightIndex, 0.0);
        ois->setPricingEngine(ext::make_shared<DiscountingSwapEngine>(vars.termStructure));
        return ois;
    };

    auto itmOIS = makeOIS(0.8 * atmRate);
    auto atmOIS = makeOIS(atmRate);
    auto otmOIS = makeOIS(1.2 * atmRate);

    // Build Bermudan exercise from fixed leg
    std::vector<Date> exerciseDates;
    for (const auto& cf : atmOIS->fixedLeg()) {
        auto coupon = coupon_cast(cf);
        exerciseDates.push_back(coupon->accrualStartDate());
    }
    auto exercise = ext::make_shared<BermudanExercise>(exerciseDates);

    Real a = 0.048696, sigma = 0.0058904;
    auto model = ext::make_shared<HullWhite>(vars.termStructure, a, sigma);
    auto fdmEngine = ext::make_shared<FdHullWhiteSwaptionEngine>(model);

    // Price OIS Bermudan swaptions
    Swaption itmSwaption(itmOIS, exercise);
    itmSwaption.setPricingEngine(fdmEngine);
    Real itmValue = itmSwaption.NPV();

    Swaption atmSwaption(atmOIS, exercise);
    atmSwaption.setPricingEngine(fdmEngine);
    Real atmValue = atmSwaption.NPV();

    Swaption otmSwaption(otmOIS, exercise);
    otmSwaption.setPricingEngine(fdmEngine);
    Real otmValue = otmSwaption.NPV();

    // OIS Bermudan should produce positive values
    if (itmValue <= 0.0)
        BOOST_ERROR("ITM OIS Bermudan swaption has non-positive value: "
                    << itmValue);
    if (atmValue <= 0.0)
        BOOST_ERROR("ATM OIS Bermudan swaption has non-positive value: "
                    << atmValue);
    if (otmValue <= 0.0)
        BOOST_ERROR("OTM OIS Bermudan swaption has non-positive value: "
                    << otmValue);

    // ITM > ATM > OTM monotonicity
    if (itmValue <= atmValue)
        BOOST_ERROR("ITM OIS Bermudan (" << itmValue
                    << ") should exceed ATM (" << atmValue << ")");
    if (atmValue <= otmValue)
        BOOST_ERROR("ATM OIS Bermudan (" << atmValue
                    << ") should exceed OTM (" << otmValue << ")");

    // Compare with VanillaSwap Bermudan - under HW, difference should be small
    auto itmVanilla = vars.makeSwap(0.8 * atmRate);
    auto atmVanilla = vars.makeSwap(atmRate);
    auto otmVanilla = vars.makeSwap(1.2 * atmRate);

    Swaption itmVS(itmVanilla, exercise);
    itmVS.setPricingEngine(fdmEngine);
    Swaption atmVS(atmVanilla, exercise);
    atmVS.setPricingEngine(fdmEngine);
    Swaption otmVS(otmVanilla, exercise);
    otmVS.setPricingEngine(fdmEngine);

    // Under single-factor HW with flat curve, VanillaSwap and OIS
    // Bermudans should be close (floating leg ≈ par in both cases).
    // Allow up to 5% relative difference.
    Real relTol = 0.05;

    auto relDiff = [](Real a, Real b) {
        return std::fabs(a - b) / std::max(std::fabs(b), 1e-10);
    };
    Real itmDiff = relDiff(itmValue, itmVS.NPV());
    Real atmDiff = relDiff(atmValue, atmVS.NPV());
    Real otmDiff = relDiff(otmValue, otmVS.NPV());

    if (itmDiff > relTol)
        BOOST_ERROR("ITM OIS vs VanillaSwap Bermudan difference too large: "
                    << std::setprecision(16) << std::scientific
                    << itmValue << " vs " << itmVS.NPV()
                    << " (rel diff " << itmDiff << ")");
    if (atmDiff > relTol)
        BOOST_ERROR("ATM OIS vs VanillaSwap Bermudan difference too large: "
                    << std::setprecision(16) << std::scientific
                    << atmValue << " vs " << atmVS.NPV()
                    << " (rel diff " << atmDiff << ")");
    if (otmDiff > relTol)
        BOOST_ERROR("OTM OIS vs VanillaSwap Bermudan difference too large: "
                    << std::setprecision(16) << std::scientific
                    << otmValue << " vs " << otmVS.NPV()
                    << " (rel diff " << otmDiff << ")");
}

BOOST_AUTO_TEST_CASE(testBermudanOISSwaptionWithG2) {

    BOOST_TEST_MESSAGE(
        "Testing Bermudan swaption with OIS underlying and G2 model...");

    CommonVars vars;

    vars.today = Date(15, February, 2002);
    Settings::instance().evaluationDate() = vars.today;
    vars.settlement = Date(19, February, 2002);

    vars.termStructure.linkTo(flatRate(vars.settlement,
                                       0.04875825,
                                       Actual365Fixed()));

    auto overnightIndex = ext::make_shared<Eonia>(vars.termStructure);

    Date start = vars.calendar.advance(vars.settlement, vars.startYears, Years);
    Date maturity = vars.calendar.advance(start, vars.length, Years);

    Schedule fixedSchedule(start, maturity,
                           Period(vars.fixedFrequency),
                           vars.calendar,
                           vars.fixedConvention,
                           vars.fixedConvention,
                           DateGeneration::Forward, false);
    Schedule overnightSchedule(start, maturity,
                               Period(vars.floatingFrequency),
                               vars.calendar,
                               vars.floatingConvention,
                               vars.floatingConvention,
                               DateGeneration::Forward, false);

    // Under a flat single curve, the VanillaSwap ATM rate equals the OIS ATM rate
    Rate atmRate = vars.makeSwap(0.0)->fairRate();

    auto atmOIS = ext::make_shared<OvernightIndexedSwap>(
        vars.type, vars.nominal,
        fixedSchedule, atmRate, vars.fixedDayCount,
        overnightSchedule, overnightIndex, 0.0);
    atmOIS->setPricingEngine(ext::make_shared<DiscountingSwapEngine>(vars.termStructure));

    std::vector<Date> exerciseDates;
    for (const auto& cf : atmOIS->fixedLeg()) {
        auto coupon = coupon_cast(cf);
        exerciseDates.push_back(coupon->accrualStartDate());
    }
    auto exercise = ext::make_shared<BermudanExercise>(exerciseDates);

    auto model = ext::make_shared<G2>(vars.termStructure);
    auto fdmEngine = ext::make_shared<FdG2SwaptionEngine>(model);

    Swaption oisSwaption(atmOIS, exercise);
    oisSwaption.setPricingEngine(fdmEngine);
    Real oisValue = oisSwaption.NPV();

    if (oisValue <= 0.0)
        BOOST_ERROR("ATM OIS Bermudan swaption (G2) has non-positive value: "
                    << oisValue);

    // Compare with VanillaSwap Bermudan
    auto atmVanilla = vars.makeSwap(atmRate);
    Swaption vsSwaption(atmVanilla, exercise);
    vsSwaption.setPricingEngine(fdmEngine);
    Real vsValue = vsSwaption.NPV();

    Real relDiff = std::fabs(oisValue - vsValue) / std::max(std::fabs(vsValue), 1e-10);
    Real relTol = 0.05;
    if (relDiff > relTol)
        BOOST_ERROR("ATM OIS vs VanillaSwap Bermudan (G2) difference too large: "
                    << std::setprecision(16) << std::scientific
                    << oisValue << " vs " << vsValue
                    << " (rel diff " << relDiff << ")");
}

BOOST_AUTO_TEST_CASE(testBermudanOISSwaptionPreservesFeatures) {

    BOOST_TEST_MESSAGE(
        "Testing that Bermudan OIS swaption preserves averaging and lockout...");

    CommonVars vars;

    vars.today = Date(15, February, 2002);
    Settings::instance().evaluationDate() = vars.today;
    vars.settlement = Date(19, February, 2002);

    vars.termStructure.linkTo(flatRate(vars.settlement,
                                       0.04875825,
                                       Actual365Fixed()));

    auto overnightIndex = ext::make_shared<Eonia>(vars.termStructure);

    Date start = vars.calendar.advance(vars.settlement, vars.startYears, Years);
    Date maturity = vars.calendar.advance(start, vars.length, Years);

    Schedule fixedSchedule(start, maturity,
                           Period(vars.fixedFrequency),
                           vars.calendar,
                           vars.fixedConvention,
                           vars.fixedConvention,
                           DateGeneration::Forward, false);
    Schedule overnightSchedule(start, maturity,
                               Period(vars.floatingFrequency),
                               vars.calendar,
                               vars.floatingConvention,
                               vars.floatingConvention,
                               DateGeneration::Forward, false);

    // Under a flat single curve, the VanillaSwap ATM rate equals the OIS ATM rate
    Rate atmRate = vars.makeSwap(0.0)->fairRate();

    auto makeOIS = [&](RateAveraging::Type avg, Natural lockout) {
        auto ois = ext::make_shared<OvernightIndexedSwap>(
            vars.type, vars.nominal,
            fixedSchedule, atmRate, vars.fixedDayCount,
            overnightSchedule, overnightIndex, 0.0,
            0,                    // paymentLag
            vars.floatingConvention,
            Calendar(),           // paymentCalendar
            false,                // telescopicValueDates
            avg,
            Null<Natural>(),      // lookbackDays
            lockout);
        ois->setPricingEngine(ext::make_shared<DiscountingSwapEngine>(vars.termStructure));
        return ois;
    };

    // Build exercise from fixed leg
    auto refOIS = makeOIS(RateAveraging::Compound, 0);
    std::vector<Date> exerciseDates;
    for (const auto& cf : refOIS->fixedLeg()) {
        auto coupon = coupon_cast(cf);
        exerciseDates.push_back(coupon->accrualStartDate());
    }
    auto exercise = ext::make_shared<BermudanExercise>(exerciseDates);

    Real a = 0.048696, sigma = 0.0058904;
    auto model = ext::make_shared<HullWhite>(vars.termStructure, a, sigma);
    auto fdmEngine = ext::make_shared<FdHullWhiteSwaptionEngine>(model);

    // Price with compound averaging (default)
    auto compoundOIS = makeOIS(RateAveraging::Compound, 0);
    Swaption compoundSwaption(compoundOIS, exercise);
    compoundSwaption.setPricingEngine(fdmEngine);
    Real compoundValue = compoundSwaption.NPV();

    // Price with simple averaging — should differ meaningfully
    auto simpleOIS = makeOIS(RateAveraging::Simple, 0);
    Swaption simpleSwaption(simpleOIS, exercise);
    simpleSwaption.setPricingEngine(fdmEngine);
    Real simpleValue = simpleSwaption.NPV();

    // Simple vs compound averaging produces ~9-10% difference at 5% rate
    // level (arithmetic vs geometric compounding over semi-annual periods).
    // Use a conservative 0.1% floor to avoid false passes.
    Real avgDiff = std::fabs(compoundValue - simpleValue)
                   / std::max(compoundValue, 1e-10);
    if (avgDiff < 0.001)
        BOOST_ERROR("Simple vs compound OIS Bermudan should differ,"
                    << " got " << std::setprecision(16) << std::scientific
                    << avgDiff * 100 << "% (compound=" << compoundValue
                    << ", simple=" << simpleValue << ")");

    // Price with lockout — should differ from plain compound
    auto lockoutOIS = makeOIS(RateAveraging::Compound, 5);
    Swaption lockoutSwaption(lockoutOIS, exercise);
    lockoutSwaption.setPricingEngine(fdmEngine);
    Real lockoutValue = lockoutSwaption.NPV();

    // Lockout freezes the last N fixings, producing a small but
    // non-zero change. Use relative tolerance rather than exact equality.
    Real lockDiff = std::fabs(lockoutValue - compoundValue)
                    / std::max(compoundValue, 1e-10);
    if (lockDiff < 1e-8)
        BOOST_ERROR("5-day lockout OIS Bermudan should differ from plain,"
                    << " rel diff = " << std::setprecision(16) << std::scientific
                    << lockDiff
                    << " (lockout=" << lockoutValue
                    << ", plain=" << compoundValue << ")");
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
