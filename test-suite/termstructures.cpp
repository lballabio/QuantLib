/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2003 RiskMap srl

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
#include <ql/experimental/commodities/commoditycurve.hpp>
#include <cmath>
#include <ql/shared_ptr.hpp>
#include <ql/termstructures/yield/compositezeroyieldstructure.hpp>
#include <ql/termstructures/yield/ratehelpers.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/termstructures/yield/piecewiseyieldcurve.hpp>
#include <ql/termstructures/yield/impliedtermstructure.hpp>
#include <ql/termstructures/yield/forwardspreadedtermstructure.hpp>
#include <ql/termstructures/yield/piecewiseforwardspreadedtermstructure.hpp>
#include <ql/termstructures/yield/shiftedtermstructure.hpp>
#include <ql/termstructures/yield/splicedtermstructure.hpp>
#include <ql/termstructures/yield/zerospreadedtermstructure.hpp>
#include <ql/time/calendars/target.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/thirty360.hpp>
#include <ql/math/comparison.hpp>
#include <ql/math/interpolation.hpp>
#include <ql/math/interpolations/forwardflatinterpolation.hpp>
#include <ql/indexes/iborindex.hpp>
#include <ql/currency.hpp>
#include <ql/utilities/dataformatters.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(TermStructureTests)

struct Datum {
    Integer n;
    TimeUnit units;
    Rate rate;
};

struct CommonVars {
    // common data
    Calendar calendar;
    Natural settlementDays;
    ext::shared_ptr<YieldTermStructure> termStructure;
    ext::shared_ptr<YieldTermStructure> dummyTermStructure;

    // setup
    CommonVars() {
        calendar = TARGET();
        settlementDays = 2;
        Date today = calendar.adjust(Date::todaysDate());
        Settings::instance().evaluationDate() = today;
        Date settlement = calendar.advance(today,settlementDays,Days);
        Datum depositData[] = {
            { 1, Months, 4.581 },
            { 2, Months, 4.573 },
            { 3, Months, 4.557 },
            { 6, Months, 4.496 },
            { 9, Months, 4.490 }
        };
        Datum swapData[] = {
            {  1, Years, 4.54 },
            {  5, Years, 4.99 },
            { 10, Years, 5.47 },
            { 20, Years, 5.89 },
            { 30, Years, 5.96 }
        };
        Size deposits = std::size(depositData),
            swaps = std::size(swapData);

        std::vector<ext::shared_ptr<RateHelper> > instruments(deposits+swaps);
        for (Size i=0; i<deposits; i++) {
            instruments[i] = ext::shared_ptr<RateHelper>(new
                    DepositRateHelper(depositData[i].rate/100,
                                      depositData[i].n*depositData[i].units,
                                      settlementDays, calendar,
                                      ModifiedFollowing, true,
                                      Actual360()));
        }
        ext::shared_ptr<IborIndex> index(new IborIndex("dummy",
                                                       6*Months,
                                                       settlementDays,
                                                       Currency(),
                                                       calendar,
                                                       ModifiedFollowing,
                                                       false,
                                                       Actual360()));
        for (Size i=0; i<swaps; ++i) {
            instruments[i+deposits] = ext::shared_ptr<RateHelper>(new
                    SwapRateHelper(swapData[i].rate/100,
                                   swapData[i].n*swapData[i].units,
                                   calendar,
                                   Annual, Unadjusted, Thirty360(Thirty360::BondBasis),
                                   index));
        }
        termStructure = ext::shared_ptr<YieldTermStructure>(new
                PiecewiseYieldCurve<Discount,LogLinear>(settlement,
                                                        instruments, Actual360()));
        dummyTermStructure = ext::shared_ptr<YieldTermStructure>(new
                PiecewiseYieldCurve<Discount,LogLinear>(settlement,
                                                        instruments, Actual360()));
    }
};

Real sub(Real x, Real y) { return x - y; }


BOOST_AUTO_TEST_CASE(testReferenceChange) {

    BOOST_TEST_MESSAGE("Testing term structure against evaluation date change...");

    CommonVars vars;

    ext::shared_ptr<SimpleQuote> flatRate (new SimpleQuote);
    Handle<Quote> flatRateHandle(flatRate);
    vars.termStructure = ext::shared_ptr<YieldTermStructure>(
                          new FlatForward(vars.settlementDays, NullCalendar(),
                                          flatRateHandle, Actual360()));
    Date today = Settings::instance().evaluationDate();
    flatRate->setValue(.03);
    Integer days[] = { 10, 30, 60, 120, 360, 720 };
    Size i;

    std::vector<DiscountFactor> expected(std::size(days));
    for (i=0; i<std::size(days); i++)
        expected[i] = vars.termStructure->discount(today+days[i]);

    Settings::instance().evaluationDate() = today+30;
    std::vector<DiscountFactor> calculated(std::size(days));
    for (i=0; i<std::size(days); i++)
        calculated[i] = vars.termStructure->discount(today+30+days[i]);

    for (i=0; i<std::size(days); i++) {
        if (!close(expected[i],calculated[i]))
            BOOST_ERROR("\n  Discount at " << days[i] << " days:\n"
                        << std::setprecision(12)
                        << "    before date change: " << expected[i] << "\n"
                        << "    after date change:  " << calculated[i]);
    }
}

BOOST_AUTO_TEST_CASE(testImplied) {

    BOOST_TEST_MESSAGE("Testing consistency of implied term structure...");

    CommonVars vars;

    auto flatRate = ext::make_shared<SimpleQuote>();
    vars.termStructure = ext::make_shared<FlatForward>(
        vars.settlementDays, NullCalendar(), Handle<Quote>(flatRate), Actual360());
    Real tolerance = 1.0e-10;
    Date today = Settings::instance().evaluationDate();
    Date newToday = today + 3*Years;
    Date newSettlement = vars.calendar.advance(newToday,
                                               vars.settlementDays,Days);
    Date testDate = newSettlement + 5*Years;
    ext::shared_ptr<YieldTermStructure> implied(
        new ImpliedTermStructure(Handle<YieldTermStructure>(vars.termStructure),
                                 newSettlement));
    for (int i = 1; i < 4; i++) {
        flatRate->setValue(i / 100.0);
        DiscountFactor baseDiscount = vars.termStructure->discount(newSettlement);
        DiscountFactor discount = vars.termStructure->discount(testDate);
        DiscountFactor impliedDiscount = implied->discount(testDate);
        if (std::fabs(discount - baseDiscount*impliedDiscount) > tolerance)
            BOOST_ERROR(
                "unable to reproduce discount from implied curve\n"
                << std::fixed << std::setprecision(10)
                << "    calculated: " << baseDiscount*impliedDiscount << "\n"
                << "    expected:   " << discount);
    }
}

BOOST_AUTO_TEST_CASE(testImpliedObs) {

    BOOST_TEST_MESSAGE("Testing observability of implied term structure...");

    CommonVars vars;

    Date today = Settings::instance().evaluationDate();
    Date newToday = today + 3*Years;
    Date newSettlement = vars.calendar.advance(newToday,
                                               vars.settlementDays,Days);
    RelinkableHandle<YieldTermStructure> h;
    ext::shared_ptr<YieldTermStructure> implied(
                                  new ImpliedTermStructure(h, newSettlement));
    Flag flag;
    flag.registerWith(implied);
    h.linkTo(vars.termStructure);
    if (!flag.isUp())
        BOOST_ERROR("Observer was not notified of term structure change");
}

BOOST_AUTO_TEST_CASE(testFSpreaded) {

    BOOST_TEST_MESSAGE("Testing consistency of forward-spreaded term structure...");

    CommonVars vars;

    Real tolerance = 1.0e-10;
    ext::shared_ptr<Quote> me(new SimpleQuote(0.01));
    Handle<Quote> mh(me);
    ext::shared_ptr<YieldTermStructure> spreaded(
        new ForwardSpreadedTermStructure(
            Handle<YieldTermStructure>(vars.termStructure),mh));
    Date testDate = vars.termStructure->referenceDate() + 5*Years;
    DayCounter tsdc  = vars.termStructure->dayCounter();
    DayCounter sprdc = spreaded->dayCounter();
    Rate forward = vars.termStructure->forwardRate(testDate, testDate, tsdc,
                                                   Continuous, NoFrequency);
    Rate spreadedForward = spreaded->forwardRate(testDate, testDate, sprdc,
                                                 Continuous, NoFrequency);
    if (std::fabs(forward - (spreadedForward-me->value())) > tolerance)
        BOOST_ERROR(
            "unable to reproduce forward from spreaded curve\n"
            << std::setprecision(10)
            << "    calculated: "
            << io::rate(spreadedForward-me->value()) << "\n"
            << "    expected:   " << io::rate(forward));
}

BOOST_AUTO_TEST_CASE(testFSpreadedObs) {

    BOOST_TEST_MESSAGE("Testing observability of forward-spreaded "
                       "term structure...");

    CommonVars vars;

    auto me = ext::make_shared<SimpleQuote>(0.01);
    Handle<Quote> mh(me);
    RelinkableHandle<YieldTermStructure> h; //(vars.dummyTermStructure);
    ext::shared_ptr<YieldTermStructure> spreaded(
        new ForwardSpreadedTermStructure(h,mh));
    Flag flag;
    flag.registerWith(spreaded);
    h.linkTo(vars.termStructure);
    if (!flag.isUp())
        BOOST_ERROR("Observer was not notified of term structure change");
    flag.lower();
    me->setValue(0.005);
    if (!flag.isUp())
        BOOST_ERROR("Observer was not notified of spread change");
}

BOOST_AUTO_TEST_CASE(testZSpreaded) {

    BOOST_TEST_MESSAGE("Testing consistency of zero-spreaded term structure...");

    CommonVars vars;

    Real tolerance = 1.0e-10;
    ext::shared_ptr<Quote> me(new SimpleQuote(0.01));
    Handle<Quote> mh(me);
    ext::shared_ptr<YieldTermStructure> spreaded(
        new ZeroSpreadedTermStructure(
            Handle<YieldTermStructure>(vars.termStructure),mh));
    Date testDate = vars.termStructure->referenceDate() + 5*Years;
    DayCounter rfdc  = vars.termStructure->dayCounter();
    Rate zero = vars.termStructure->zeroRate(testDate, rfdc,
                                             Continuous, NoFrequency);
    Rate spreadedZero = spreaded->zeroRate(testDate, rfdc,
                                           Continuous, NoFrequency);
    if (std::fabs(zero - (spreadedZero-me->value())) > tolerance)
        BOOST_ERROR(
            "unable to reproduce zero yield from spreaded curve\n"
            << std::setprecision(10)
            << "    calculated: " << io::rate(spreadedZero-me->value()) << "\n"
            << "    expected:   " << io::rate(zero));
}

BOOST_AUTO_TEST_CASE(testZSpreadedObs) {

    BOOST_TEST_MESSAGE("Testing observability of zero-spreaded term structure...");

    CommonVars vars;

    auto me = ext::make_shared<SimpleQuote>(0.01);
    Handle<Quote> mh(me);
    RelinkableHandle<YieldTermStructure> h(vars.dummyTermStructure);

    ext::shared_ptr<YieldTermStructure> spreaded(
        new ZeroSpreadedTermStructure(h,mh));
    Flag flag;
    flag.registerWith(spreaded);
    h.linkTo(vars.termStructure);
    if (!flag.isUp())
        BOOST_ERROR("Observer was not notified of term structure change");
    flag.lower();
    me->setValue(0.005);
    if (!flag.isUp())
        BOOST_ERROR("Observer was not notified of spread change");
}

BOOST_AUTO_TEST_CASE(testCreateWithNullUnderlying) {
    BOOST_TEST_MESSAGE(
        "Testing that a zero-spreaded curve can be created with "
        "a null underlying curve...");

    CommonVars vars;

    Handle<Quote> spread(ext::shared_ptr<Quote>(new SimpleQuote(0.01)));
    RelinkableHandle<YieldTermStructure> underlying;
    // this shouldn't throw
    ext::shared_ptr<YieldTermStructure> spreaded(
        new ZeroSpreadedTermStructure(underlying,spread));
    // if we do this, the curve can work.
    underlying.linkTo(vars.termStructure);
    // check that we can use it
    spreaded->referenceDate();
}

BOOST_AUTO_TEST_CASE(testLinearInterpolationSpreadedForwardRate) {

    BOOST_TEST_MESSAGE("Testing linear interpolation of forward rates between two dates...");

    CommonVars vars;

    // Define the forward rate spreads
    auto calendar = vars.calendar;
    auto dc = vars.termStructure->dayCounter();
    Date today = Settings::instance().evaluationDate();
    Date settlement = calendar.advance(today, vars.settlementDays, Days);
    auto spread1 = ext::make_shared<SimpleQuote>(0.02);
    auto spread2 = ext::make_shared<SimpleQuote>(0.03);
    std::vector<Handle<Quote>> spreads = { Handle<Quote>(spread1), Handle<Quote>(spread2) };

    // Define the dates where spreads are specified
    std::vector<Date> spreadDates = { vars.calendar.advance(today, 100, Days),
                                      vars.calendar.advance(today, 150, Days) };

    Date interpolationDate = vars.calendar.advance(today, 120, Days);

    // Create the forward spreaded term structure
    ext::shared_ptr<YieldTermStructure> spreadedTermStructure =
        ext::make_shared<InterpolatedPiecewiseForwardSpreadedTermStructure<Linear>>(
                        Handle<YieldTermStructure>(vars.termStructure),
                        spreads, spreadDates);

    // Reference dates
    Date d0 = vars.calendar.advance(today, 100, Days);
    Date d1 = vars.calendar.advance(today, 150, Days);
    Date d2 = vars.calendar.advance(today, 120, Days);

    // Compute expected interpolated forward rate
    Real time0 = dc.yearFraction(settlement, d0);
    Real time1 = dc.yearFraction(settlement, d1);
    Real time2 = dc.yearFraction(settlement, d2);

    Real m = (0.03 - 0.02) / (time1 - time0);

    Time t = dc.yearFraction(settlement, interpolationDate);
    Rate expectedForwardRate = vars.termStructure->forwardRate(t, t, Continuous, NoFrequency, true) + (m * (time2 - time0) + 0.02);
    Rate interpolatedForwardRate = spreadedTermStructure->forwardRate(t, t, Continuous, NoFrequency, true);

    Real tolerance = 1e-9;

    if (std::fabs(interpolatedForwardRate - expectedForwardRate) > tolerance)
        BOOST_ERROR(
            "unable to reproduce interpolated forward rate\n"
            << std::setprecision(10)
            << "    calculated: " << io::rate(interpolatedForwardRate) << "\n"
            << "    expected: "   << io::rate(expectedForwardRate));
}

BOOST_AUTO_TEST_CASE(testForwardFlatInterpolationSpreadedForwardRate) {

    BOOST_TEST_MESSAGE("Testing forward flat interpolation of forward rates between two dates...");

    CommonVars vars;

    auto dc = vars.termStructure->dayCounter();
    Date today = Settings::instance().evaluationDate();

    // Define the forward rate spreads
    auto spread1 = ext::make_shared<SimpleQuote>(0.02);
    auto spread2 = ext::make_shared<SimpleQuote>(0.03);
    std::vector<Handle<Quote>> spreads = { Handle<Quote>(spread1), Handle<Quote>(spread2) };

    // Define the spread dates
    std::vector<Date> spreadDates = { vars.calendar.advance(today, 75, Days),
                                      vars.calendar.advance(today, 260, Days) };

    Date interpolationDate = vars.calendar.advance(today, 100, Days);

    // Create the forward spreaded term structure using ForwardFlat interpolation
    ext::shared_ptr<YieldTermStructure> spreadedTermStructure =
        ext::make_shared<InterpolatedPiecewiseForwardSpreadedTermStructure<ForwardFlat>>(
                        Handle<YieldTermStructure>(vars.termStructure),
                        spreads, spreadDates);

    Time t = dc.yearFraction(today, interpolationDate);
    Rate expectedForwardRate = vars.termStructure->forwardRate(t, t, Continuous, NoFrequency, true) +
                               spread1->value();

    Rate interpolatedForwardRate = spreadedTermStructure->forwardRate(t, t, Continuous, NoFrequency, true);

    Real tolerance = 1e-9;

    if (std::fabs(interpolatedForwardRate - expectedForwardRate) > tolerance)
        BOOST_ERROR(
            "unable to reproduce interpolated forward rate\n"
            << std::setprecision(10)
            << "    calculated: " << io::rate(interpolatedForwardRate) << "\n"
            << "    expected: "   << io::rate(expectedForwardRate));
}


BOOST_AUTO_TEST_CASE(testBackwardFlatInterpolationSpreadedForwardRate) {

    BOOST_TEST_MESSAGE("Testing backward flat interpolation of forward rates between two dates...");

    CommonVars vars;

    auto dc = vars.termStructure->dayCounter();
    Date today = Settings::instance().evaluationDate();

    // Define the forward rate spreads
    auto spread1 = ext::make_shared<SimpleQuote>(0.02);
    auto spread2 = ext::make_shared<SimpleQuote>(0.03);
    auto spread3 = ext::make_shared<SimpleQuote>(0.04);
    std::vector<Handle<Quote>> spreads = {
        Handle<Quote>(spread1), Handle<Quote>(spread2), Handle<Quote>(spread3)
    };

    // Define the spread dates
    std::vector<Date> spreadDates = { vars.calendar.advance(today, 100, Days),
                                      vars.calendar.advance(today, 200, Days),
                                      vars.calendar.advance(today, 300, Days) };

    Date interpolationDate = vars.calendar.advance(today, 110, Days);

    ext::shared_ptr<YieldTermStructure> spreadedTermStructure =
        ext::make_shared<InterpolatedPiecewiseForwardSpreadedTermStructure<BackwardFlat>>(
                        Handle<YieldTermStructure>(vars.termStructure),
                        spreads, spreadDates);

    Time t = dc.yearFraction(today, interpolationDate);
    Rate expectedForwardRate = vars.termStructure->forwardRate(t, t, Continuous, NoFrequency, true) +
                               spread2->value();

    Rate interpolatedForwardRate = spreadedTermStructure->forwardRate(t, t, Continuous, NoFrequency, true);

    Real tolerance = 1e-9;

    if (std::fabs(interpolatedForwardRate - expectedForwardRate) > tolerance)
        BOOST_ERROR(
            "unable to reproduce interpolated forward rate\n"
            << std::setprecision(10)
            << "    calculated: " << io::rate(interpolatedForwardRate) << "\n"
            << "    expected: "   << io::rate(expectedForwardRate));
}


BOOST_AUTO_TEST_CASE(testZeroRatesWithBackwardFlatForwardSpreads) {
    BOOST_TEST_MESSAGE("Testing zero rates from backward-flat forward spreads...");

    const Date referenceDate = Settings::instance().evaluationDate();
    const Handle<YieldTermStructure> base(
        ext::make_shared<FlatForward>(referenceDate, 0.04, Actual365Fixed()));
    const std::vector<Handle<Quote>> spreads = {
        Handle<Quote>(ext::make_shared<SimpleQuote>(0.01)),
        Handle<Quote>(ext::make_shared<SimpleQuote>(-0.005)),
        Handle<Quote>(ext::make_shared<SimpleQuote>(0.005))};
    const InterpolatedPiecewiseForwardSpreadedTermStructure<BackwardFlat> curve(
        base, spreads, {referenceDate + 365, referenceDate + 3 * 365, referenceDate + 5 * 365});

    // The first year at +100 bp exactly offsets the next two at -50 bp.
    // The next interval contributes +50 bp per year.
    const auto zeroSpread = [&](Time t) -> Spread {
        return curve.zeroRate(t, Continuous).rate() - base->zeroRate(t, Continuous).rate();
    };
    QL_CHECK_SMALL(zeroSpread(2.0) - 0.005 / 2, 1e-12);
    QL_CHECK_SMALL(zeroSpread(3.0), 1e-12);
    QL_CHECK_SMALL(zeroSpread(4.0) - 0.005 / 4, 1e-12);
}


BOOST_AUTO_TEST_CASE(testDiscountsWithLinearForwardSpreads) {
    BOOST_TEST_MESSAGE("Testing discount factors with a delayed first forward spread...");

    const Date referenceDate = Settings::instance().evaluationDate();
    const Handle<YieldTermStructure> base(
        ext::make_shared<FlatForward>(referenceDate, 0.04, Actual365Fixed()));
    const auto firstSpread = ext::make_shared<SimpleQuote>(0.01);
    const std::vector<Handle<Quote>> spreads = {
        Handle<Quote>(firstSpread), Handle<Quote>(ext::make_shared<SimpleQuote>(0.03))};
    const InterpolatedPiecewiseForwardSpreadedTermStructure<Linear> curve(
        base, spreads, {referenceDate + 365, referenceDate + 3 * 365});

    // Flat at 1% until year one, linear to 3% at year three, then flat.
    // A unit payment is discounted by exp(-area) relative to the base curve.
    struct DiscountCase {
        Time t;
        Real area;
    };
    const DiscountCase cases[] = {
        {0.5, 0.005},
        {1.0, 0.010},
        {2.0, 0.010 + (0.01 + 0.02) / 2},
        {3.0, 0.010 + 2 * (0.01 + 0.03) / 2},
        {4.0, 0.010 + 2 * (0.01 + 0.03) / 2 + 0.03}
    };
    for (const auto& test : cases) {
        BOOST_TEST_CONTEXT("maturity = " << test.t) {
            const DiscountFactor ratio =
                curve.discount(test.t, true) / base->discount(test.t);
            QL_CHECK_CLOSE_FRACTION(ratio, std::exp(-test.area), 1e-12);
        }
    }

    // With a zero first spread there is no missing area. Extending the
    // slope to the left would still change the six-month discount factor.
    firstSpread->setValue(0.0);
    QL_CHECK_CLOSE_FRACTION(curve.discount(0.5), base->discount(0.5), 1e-12);
}


BOOST_AUTO_TEST_CASE(testForwardSpreadsAfterReferenceDateChange) {
    BOOST_TEST_MESSAGE("Testing forward spreads as the reference date passes the quotes...");

    const Date referenceDate = Settings::instance().evaluationDate();
    RelinkableHandle<YieldTermStructure> base;
    const std::vector<Handle<Quote>> spreads = {
        Handle<Quote>(ext::make_shared<SimpleQuote>(0.01)),
        Handle<Quote>(ext::make_shared<SimpleQuote>(0.03))};
    const InterpolatedPiecewiseForwardSpreadedTermStructure<Linear> curve(
        base, spreads, {referenceDate, referenceDate + 2 * 365});

    const auto checkDiscountRatio = [&](Time t, Real area) {
        BOOST_TEST_CONTEXT("reference date = " << base->referenceDate() << ", maturity = " << t) {
            const DiscountFactor ratio = curve.discount(t, true) / base->discount(t);
            QL_CHECK_CLOSE_FRACTION(ratio, std::exp(-area), 1e-12);
        }
    };

    // At the first quote the one-year spread averages 1% and 2%.
    base.linkTo(ext::make_shared<FlatForward>(referenceDate, 0.04, Actual365Fixed()));
    checkDiscountRatio(1.0, 0.015);

    // Halfway between the quotes the spread starts at 2%. Only the
    // remaining trapezoid and any flat tail contribute to the price.
    base.linkTo(ext::make_shared<FlatForward>(referenceDate + 365, 0.04, Actual365Fixed()));
    checkDiscountRatio(0.5, 0.5 * (0.02 + 0.025) / 2);
    checkDiscountRatio(1.0, 0.025);
    checkDiscountRatio(2.0, 0.025 + 0.03);

    // Once both quotes have expired, the whole interval is in the flat tail.
    base.linkTo(ext::make_shared<FlatForward>(referenceDate + 3 * 365, 0.04, Actual365Fixed()));
    checkDiscountRatio(1.0, 0.03);
}


BOOST_AUTO_TEST_CASE(testLinkToNullUnderlying) {
    BOOST_TEST_MESSAGE(
        "Testing that an underlying curve can be relinked to "
        "a null underlying curve...");

    CommonVars vars;

    Handle<Quote> spread(ext::shared_ptr<Quote>(new SimpleQuote(0.01)));
    RelinkableHandle<YieldTermStructure> underlying(vars.termStructure);
    ext::shared_ptr<YieldTermStructure> spreaded(
        new ZeroSpreadedTermStructure(underlying,spread));
    // check that we can use it
    spreaded->referenceDate();
    // if we do this, the curve can't work anymore. But it shouldn't
    // throw as long as we don't try to use it.
    underlying.reset();
}

BOOST_AUTO_TEST_CASE(testCompositeZeroYieldStructures) {
    BOOST_TEST_MESSAGE(
        "Testing composite zero yield structures...");

    Settings::instance().evaluationDate() = Date(10, Nov, 2017);

    // First curve
    std::vector<Date> dates = {Date(10, Nov, 2017), Date(13, Nov, 2017), Date(12, Feb, 2018),
                               Date(10, May, 2018), Date(10, Aug, 2018), Date(12, Nov, 2018),
                               Date(21, Dec, 2018), Date(15, Jan, 2020), Date(31, Mar, 2021),
                               Date(28, Feb, 2023), Date(21, Dec, 2026), Date(31, Jan, 2030),
                               Date(28, Feb, 2031), Date(31, Mar, 2036), Date(28, Feb, 2041),
                               Date(28, Feb, 2048), Date(31, Dec, 2141)};

    std::vector<Rate> rates = {0.0655823213132524, 0.0655823213132524, 0.0699455024156877,
                               0.0799107139233497, 0.0813931951022577, 0.0841615820666691,
                               0.0501297919004145, 0.0823483583439658, 0.0860720030924466,
                               0.0922887604375688, 0.10588902278996,   0.117021968693922,
                               0.109824660896137,  0.109231572878364,  0.119218123236241,
                               0.128647300167664,  0.0506086995288751};

    ext::shared_ptr<YieldTermStructure> termStructure1 = ext::shared_ptr<YieldTermStructure>(
        new ForwardCurve(dates, rates, Actual365Fixed(), NullCalendar()));

    // Second curve
    dates = {Date(10, Nov, 2017), Date(13, Nov, 2017), Date(11, Dec, 2017), Date(12, Feb, 2018),
             Date(10, May, 2018), Date(31, Jan, 2022), Date(7, Dec, 2023),  Date(31, Jan, 2025),
             Date(31, Mar, 2028), Date(7, Dec, 2033),  Date(1, Feb, 2038),  Date(2, Apr, 2046),
             Date(2, Jan, 2051),  Date(31, Dec, 2141)};

    rates = {0.056656806197189,  0.056656806197189,  0.0419541633454473, 0.0286681050019797,
             0.0148840226959593, 0.0246680238374363, 0.0255349067810599, 0.0298907184711927,
             0.0263943927922053, 0.0291924526539802, 0.0270049276163556, 0.028775807327614,
             0.0293567711641792, 0.010518655099659};

    ext::shared_ptr<YieldTermStructure> termStructure2 = ext::shared_ptr<YieldTermStructure>(
        new ForwardCurve(dates, rates, Actual365Fixed(), NullCalendar()));

    typedef Real(*binary_f)(Real, Real);

    ext::shared_ptr<YieldTermStructure> compoundCurve = ext::shared_ptr<YieldTermStructure>(
        new CompositeZeroYieldStructure<binary_f>(Handle<YieldTermStructure>(termStructure1), Handle<YieldTermStructure>(termStructure2), sub));

    // Expected values
    dates = {Date(10, Nov, 2017), Date(15, Dec, 2017), Date(15, Jun, 2018), Date(15, Sep, 2029),
             Date(15, Sep, 2038), Date(15, Mar, 2046), Date(15, Dec, 2141)};

    rates = {0.00892551511527986, 0.0278755322562788, 0.0512001768603456, 0.0729941474263546,
             0.0778333309498459,  0.0828451659139004, 0.0503573807521742};

    Real tolerance = 1.0e-10;
    for (Size i = 0; i < dates.size(); ++i) {
        Rate actual = compoundCurve->zeroRate(dates[i], Actual365Fixed(), Continuous).rate();
        Rate expected = rates[i];

        if (std::fabs(actual - expected) > tolerance)
            BOOST_ERROR(
                "unable to reproduce zero yield rate from composite input curve\n"
                << std::fixed << std::setprecision(10)
                << "    calculated: " << actual << "\n"
                << "    expected:   " << expected);
    }
}

BOOST_AUTO_TEST_CASE(testNullTimeToReference) {
    BOOST_TEST_MESSAGE("Testing zero-rate calculation for null time-to-reference...");

    Rate rate = 0.02;
    auto dayCount = Thirty360(Thirty360::BondBasis);
    auto curve = FlatForward(Date(30, August, 2023), rate, dayCount);

    // the time between August 30th and 31st is null for the 30/360 day count convention
    Rate expected = rate;
    Rate calculated = curve.zeroRate(Date(31, August, 2023), dayCount, Continuous);
    Real tolerance = 1.0e-10;

    if (std::fabs(calculated - expected) > tolerance)
        BOOST_ERROR("unable to reproduce zero yield rate from curve\n"
                    << std::fixed << std::setprecision(10)
                    << "    calculated: " << calculated << "\n"
                    << "    expected:   " << expected);
}

BOOST_AUTO_TEST_CASE(testShifted) {
    BOOST_TEST_MESSAGE("Testing consistency of shifted term structure...");

    Date today = Settings::instance().evaluationDate();
    auto flatRate = ext::make_shared<SimpleQuote>();
    auto baseTermStructure = ext::make_shared<FlatForward>(
        today, Handle<Quote>(flatRate), Actual360());
    auto shift = 3*Years;
    Date futureDate = today + shift;
    Date testDate = futureDate + 5*Years;
    auto shifted = ext::make_shared<ShiftedYieldTermStructure>(
        Handle<YieldTermStructure>(baseTermStructure), futureDate);
    for (Real rate : {0.01, 0.02, 0.03}) {
        flatRate->setValue(rate);
        QL_CHECK_CLOSE(
            shifted->discount(testDate + shift), baseTermStructure->discount(testDate), 1e-10);
    }
}

BOOST_AUTO_TEST_CASE(testSpliced) {
    BOOST_TEST_MESSAGE("Testing consistency of spliced term structure...");

    Date today = Settings::instance().evaluationDate();
    auto rate1 = ext::make_shared<SimpleQuote>();
    auto rate2 = ext::make_shared<SimpleQuote>();

    auto curve1 = ext::make_shared<FlatForward>(today, Handle<Quote>(rate1), Actual360());
    auto curve2 = ext::make_shared<FlatForward>(today + 1*Years, Handle<Quote>(rate2), Actual360());

    Date switchDate = today + 2*Years;
    auto spliced = ext::make_shared<SplicedYieldTermStructure>(
        Handle<YieldTermStructure>(curve1), Handle<YieldTermStructure>(curve2), switchDate);

    Real tolerance = 1e-10;
    for (Real r1 : {0.01, 0.02, 0.03}) {
        for (Real r2 : {0.01, 0.02, 0.03}) {
            rate1->setValue(r1);
            rate2->setValue(r2);
            Date d = today + 1*Years;
            QL_CHECK_CLOSE(spliced->discount(d), curve1->discount(d), tolerance);
            Real adj = curve1->discount(switchDate) / curve2->discount(switchDate);
            d = today + 3*Years;
            QL_CHECK_CLOSE(spliced->discount(d), (adj * curve2->discount(d)), tolerance);
            auto fwdrate = [&](Date d1, Date d2) {
                return spliced->forwardRate(d1, d2, Actual360(), Continuous).rate();
            };
            QL_CHECK_SMALL(fwdrate(switchDate-1, switchDate) - r1, tolerance);
            QL_CHECK_SMALL(fwdrate(switchDate, switchDate+1) - r2, tolerance);
            QL_CHECK_CLOSE(spliced->discount(switchDate), curve1->discount(switchDate), tolerance);
        }
    }
}

BOOST_AUTO_TEST_CASE(testWeekendDepositAndIndexedFraForecast) {
    BOOST_TEST_MESSAGE("Testing weekend rate helpers without and with historical fixings...");

    SavedSettings backup;
    const Date today(10, October, 2026); // Saturday
    Settings::instance().evaluationDate() = today;

    const auto index = ext::make_shared<IborIndex>(
        "weekend-rate-helper", 6 * Months, 2, Currency(), TARGET(),
        ModifiedFollowing, false, Actual360());
    index->clearFixings();

    const auto deposit = ext::make_shared<DepositRateHelper>(0.022, index);
    const auto fra = ext::make_shared<FraRateHelper>(0.022, 0, index);
    const auto swap = ext::make_shared<SwapRateHelper>(
        0.024, 2 * Years, TARGET(), Annual, Unadjusted,
        Thirty360(Thirty360::BondBasis), index);

    // Since #2653, the deposit and zero-start FRA begin on Tuesday, but
    // their indexed fixing is the previous Friday (before evaluation).
    const Date expectedStart(13, October, 2026);
    const Date pastFixing = index->fixingDate(expectedStart);
    BOOST_CHECK(deposit->earliestDate() == expectedStart);
    BOOST_CHECK(fra->earliestDate() == expectedStart);
    BOOST_CHECK(pastFixing < today);

    const auto bootstrappedDiscount =
        [&](const ext::shared_ptr<RateHelper>& shortRateHelper) {
            std::vector<ext::shared_ptr<RateHelper>> helpers{shortRateHelper, swap};
            const auto curve = ext::make_shared<
                PiecewiseYieldCurve<Discount, LogLinear>>(
                    today, helpers, Actual365Fixed());
            return curve->discount(Date(10, October, 2027));
        };

    // A weekend bootstrap must not demand a Friday market fixing.
    const Real depositDiscount = bootstrappedDiscount(deposit);
    const Real fraDiscount = bootstrappedDiscount(fra);
    BOOST_CHECK(std::isfinite(depositDiscount));
    BOOST_CHECK(std::isfinite(fraDiscount));
    BOOST_CHECK(depositDiscount > 0.0 && depositDiscount < 1.0);
    BOOST_CHECK(fraDiscount > 0.0 && fraDiscount < 1.0);

    // Historical fixings must not overwrite the calibration quote: both
    // deposits and indexed FRA helpers must always project from the curve.
    index->addFixing(pastFixing, 0.08);
    const Real depositWithFixing = bootstrappedDiscount(deposit);
    const Real fraWithFixing = bootstrappedDiscount(fra);
    QL_CHECK_SMALL(std::fabs(depositWithFixing - depositDiscount), 1e-12);
    QL_CHECK_SMALL(std::fabs(fraWithFixing - fraDiscount), 1e-12);
}

BOOST_AUTO_TEST_CASE(testCommodityCurve) {
    BOOST_TEST_MESSAGE("Testing commodity curve interpolation and copying...");

    const Date referenceDate(22, October, 2026);
    Settings::instance().evaluationDate() = referenceDate;
    const std::vector<Date> dates = {referenceDate, referenceDate + 30, referenceDate + 60};
    const std::vector<Real> prices = {100.0, 110.0, 90.0};
    const Actual365Fixed dayCounter;
    CommodityCurve curve("test", CommodityType(), Currency(), UnitOfMeasure(), NullCalendar(),
                         dates, prices, dayCounter);
    const InterpolatedNodes& nodes = curve;
    BOOST_CHECK(nodes.dates() == dates);
    BOOST_CHECK(nodes.data() == prices);
    BOOST_CHECK(curve.prices() == prices);
    BOOST_CHECK_EQUAL(curve.maxDate(), dates.back());
    for (Size i = 0; i < dates.size(); ++i) {
        BOOST_CHECK_EQUAL(nodes.times()[i], dayCounter.yearFraction(referenceDate, dates[i]));
        BOOST_CHECK_EQUAL(curve.price(dates[i], {}, 0), prices[i]);
    }
    BOOST_CHECK_EQUAL(curve.price(referenceDate - 1, {}, 0), 100.0);
    BOOST_CHECK_EQUAL(curve.price(referenceDate + 15, {}, 0), 100.0);
    BOOST_CHECK_EQUAL(curve.price(referenceDate + 45, {}, 0), 110.0);
    BOOST_CHECK_EQUAL(curve.price(referenceDate + 90, {}, 0), 90.0);

    CommodityCurve copied(curve);
    CommodityCurve assigned("assigned", CommodityType(), Currency(), UnitOfMeasure(),
                            NullCalendar());
    BOOST_CHECK(assigned.empty());
    assigned = curve;

    std::map<Date, Real> replacement = {{referenceDate, 200.0}, {referenceDate + 60, 210.0}};
    curve.setPrices(replacement);
    BOOST_CHECK_EQUAL(curve.price(referenceDate + 45, {}, 0), 200.0);
    BOOST_CHECK_EQUAL(copied.price(referenceDate + 45, {}, 0), 110.0);
    BOOST_CHECK_EQUAL(assigned.price(referenceDate + 45, {}, 0), 110.0);
    BOOST_CHECK(copied.data() == prices);
    BOOST_CHECK(assigned.data() == prices);

    CommodityCurve initiallyEmpty("empty", CommodityType(), Currency(), UnitOfMeasure(),
                                NullCalendar());
    initiallyEmpty.setPrices(replacement);
    BOOST_CHECK(!initiallyEmpty.empty());
    BOOST_CHECK_EQUAL(initiallyEmpty.price(referenceDate + 45, {}, 0), 200.0);
    BOOST_CHECK_EQUAL(initiallyEmpty.price(referenceDate + 90, {}, 0), 210.0);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
