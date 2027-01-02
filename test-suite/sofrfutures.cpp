/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2018 Roy Zywina
 Copyright (C) 2018 StatPro Italia srl
 Copyright (C) 2026 Kyrylo Protsenko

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
#include <ql/instruments/overnightindexfuture.hpp>
#include <ql/indexes/ibor/sofr.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/termstructures/yield/piecewiseyieldcurve.hpp>
#include <ql/termstructures/yield/overnightindexfutureratehelper.hpp>
#include <ql/termstructures/yield/zerospreadedtermstructure.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <iomanip>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(SofrFuturesTests)

struct SofrQuotes {
    Frequency freq;
    Month month;
    Year year;
    Real price;
};


BOOST_AUTO_TEST_CASE(testBootstrap) {
    BOOST_TEST_MESSAGE("Testing bootstrap over SOFR futures...");

    Date today = Date(26, October, 2018);
    Settings::instance().evaluationDate() = today;

    const SofrQuotes sofrQuotes[] = {
        {Monthly, Oct, 2018, 97.8175},
        {Monthly, Nov, 2018, 97.770},
        {Monthly, Dec, 2018, 97.685},
        {Monthly, Jan, 2019, 97.595},
        {Monthly, Feb, 2019, 97.590},
        {Monthly, Mar, 2019, 97.525},
        {Quarterly, Mar, 2019, 97.440},
        {Quarterly, Jun, 2019, 97.295},
        {Quarterly, Sep, 2019, 97.220},
        {Quarterly, Dec, 2019, 97.170},
        {Quarterly, Mar, 2020, 97.160},
        {Quarterly, Jun, 2020, 97.165},
        {Quarterly, Sep, 2020, 97.175},
    };

    ext::shared_ptr<OvernightIndex> index = ext::make_shared<Sofr>();
    index->addFixing(Date(1, October, 2018), 0.0222);
    index->addFixing(Date(2, October, 2018), 0.022);
    index->addFixing(Date(3, October, 2018), 0.022);
    index->addFixing(Date(4, October, 2018), 0.0218);
    index->addFixing(Date(5, October, 2018), 0.0216);
    index->addFixing(Date(9, October, 2018), 0.0215);
    index->addFixing(Date(10, October, 2018), 0.0215);
    index->addFixing(Date(11, October, 2018), 0.0217);
    index->addFixing(Date(12, October, 2018), 0.0218);
    index->addFixing(Date(15, October, 2018), 0.0221);
    index->addFixing(Date(16, October, 2018), 0.0218);
    index->addFixing(Date(17, October, 2018), 0.0218);
    index->addFixing(Date(18, October, 2018), 0.0219);
    index->addFixing(Date(19, October, 2018), 0.0219);
    index->addFixing(Date(22, October, 2018), 0.0218);
    index->addFixing(Date(23, October, 2018), 0.0217);
    index->addFixing(Date(24, October, 2018), 0.0218);
    index->addFixing(Date(25, October, 2018), 0.0219);

    std::vector<ext::shared_ptr<RateHelper> > helpers;
    for (const auto& sofrQuote : sofrQuotes) {
        helpers.push_back(ext::make_shared<SofrFutureRateHelper>(
            sofrQuote.price, sofrQuote.month, sofrQuote.year, sofrQuote.freq));
    }

    auto curve =
        ext::make_shared<PiecewiseYieldCurve<Discount, Linear> >(today, helpers,
                                                                 Actual365Fixed());

    // test curve with one of the futures
    ext::shared_ptr<OvernightIndex> sofr =
        ext::make_shared<Sofr>(Handle<YieldTermStructure>(curve));
    auto convQuote = ext::make_shared<SimpleQuote>();
    OvernightIndexFuture sf(sofr, Date(20, March, 2019), Date(19, June, 2019),
                            Handle<Quote>(convQuote));

    Real tolerance = 1.0e-9;
    for (auto convAdj : {0.0, 0.1}) {
        convQuote->setValue(convAdj);
        Real expected_price = 100.0 * (1 - (0.0256 + convAdj));
        Real error = std::fabs(sf.NPV() - expected_price);
        if (error > tolerance) {
            BOOST_ERROR("sample futures:\n"
                        << std::setprecision(8)
                        << "\n estimated price: " << sf.NPV()
                        << "\n expected price:  " << expected_price
                        << "\n error:           " << error
                        << "\n tolerance:       " << tolerance);
        }
    }
}


BOOST_AUTO_TEST_CASE(testBootstrapWithJuneteenth) {
    BOOST_TEST_MESSAGE(
        "Testing bootstrap over SOFR futures when third Wednesday falls on Juneteenth...");

    Date today = Date(27, June, 2024);
    Settings::instance().evaluationDate() = today;

    const SofrQuotes sofrQuotes[] = {
        {Quarterly, Jun, 2024, 97.220},
        {Quarterly, Sep, 2024, 97.170},
        {Quarterly, Dec, 2024, 97.160},
        {Quarterly, Mar, 2025, 97.165},
        {Quarterly, Jun, 2025, 97.175},
    };

    ext::shared_ptr<OvernightIndex> index = ext::make_shared<Sofr>();
    index->addFixing(Date(18, June, 2024), 0.02);
    index->addFixing(Date(20, June, 2024), 0.02);
    index->addFixing(Date(21, June, 2024), 0.02);
    index->addFixing(Date(24, June, 2024), 0.02);
    index->addFixing(Date(25, June, 2024), 0.02);
    index->addFixing(Date(26, June, 2024), 0.02);
    index->addFixing(Date(27, June, 2024), 0.02);

    std::vector<ext::shared_ptr<RateHelper> > helpers;
    for (const auto& sofrQuote : sofrQuotes) {
        helpers.push_back(ext::make_shared<SofrFutureRateHelper>(
            sofrQuote.price, sofrQuote.month, sofrQuote.year, sofrQuote.freq));
    }

    auto curve =
        ext::make_shared<PiecewiseYieldCurve<Discount, Linear> >(today, helpers,
                                                                 Actual365Fixed());

    ext::shared_ptr<OvernightIndex> sofr =
        ext::make_shared<Sofr>(Handle<YieldTermStructure>(curve));
    OvernightIndexFuture sf(sofr, Date(19, June, 2024), Date(18, September, 2024));

    Real expected_price = 97.220;
    Real tolerance = 1.0e-9;

    Real error = std::fabs(sf.NPV() - expected_price);
    if (error > tolerance) {
        BOOST_ERROR("sample futures:\n"
                    << std::setprecision(8)
                    << "\n estimated price: " << sf.NPV()
                    << "\n expected price:  " << expected_price
                    << "\n error:           " << error
                    << "\n tolerance:       " << tolerance);
    }
}


BOOST_AUTO_TEST_CASE(testCompoundedRateWithHolidayMaturity) {
    BOOST_TEST_MESSAGE(
        "Testing compounded SOFR futures when maturity is a holiday...");

    Date today(18, June, 2024);
    Settings::instance().evaluationDate() = today;

    Handle<YieldTermStructure> curve(
        ext::make_shared<FlatForward>(today, 0.0, Actual360()));
    auto sofr = ext::make_shared<Sofr>(curve);

    Rate previousFixing = 0.03;
    Rate todaysFixing = 0.09;
    sofr->addFixing(Date(17, June, 2024), previousFixing);
    sofr->addFixing(today, todaysFixing);

    Date valueDate(17, June, 2024);
    Date maturityDate(19, June, 2024); // Juneteenth
    OvernightIndexFuture future(sofr, valueDate, maturityDate);

    DayCounter dc = sofr->dayCounter();
    Real compoundFactor =
        (1.0 + previousFixing * dc.yearFraction(valueDate, today)) *
        (1.0 + todaysFixing * dc.yearFraction(today, maturityDate));
    Rate expectedRate =
        (compoundFactor - 1.0) / dc.yearFraction(valueDate, maturityDate);
    Real expectedPrice = 100.0 * (1.0 - expectedRate);

    QL_CHECK_SMALL(future.NPV() - expectedPrice, 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testCompoundedRateOnValueDate) {
    BOOST_TEST_MESSAGE("Testing compounded SOFR futures on their value date...");

    const Date valueDates[] = {Date(18, June, 2024), Date(21, June, 2024),
                              Date(20, March, 2024)};
    const Rate fixings[] = {-0.01, 0.0, 0.09};
    const DayCounter dc = Actual360();

    for (const Date& today : valueDates) {
        Settings::instance().evaluationDate() = today;
        Handle<YieldTermStructure> curve(
            ext::make_shared<FlatForward>(today, 0.04, dc));
        auto sofr = ext::make_shared<Sofr>(curve);
        const Date nextBusinessDay = sofr->fixingCalendar().advance(today, 1, Days);
        const Date quarterlyMaturity = today == Date(20, March, 2024) ?
            Date(19, June, 2024) : today + Period(3, Months);
        const Date maturities[] = {today + 1, nextBusinessDay, quarterlyMaturity};
        for (const Date& maturity : maturities) {
            OvernightIndexFuture future(sofr, today, maturity);
            const Time accrual = dc.yearFraction(today, maturity);
            const Real forecastPrice = 100.0 * (1.0 - (1.0 / curve->discount(maturity) - 1.0)
                                                        / accrual);
            // Without today's fixing the whole period is forecast as before.
            QL_CHECK_SMALL(future.NPV() - forecastPrice, 1.0e-10);
            for (Rate fixing : fixings) {
                // Reusing the future also checks invalidation after adding or replacing a fixing.
                sofr->addFixing(today, fixing, true);
                const Date fixingEnd = std::min(nextBusinessDay, maturity);
                const Real compoundFactor =
                    (1.0 + fixing * dc.yearFraction(today, fixingEnd)) *
                    curve->discount(fixingEnd) / curve->discount(maturity);
                const Real expectedPrice = 100.0 * (1.0 - (compoundFactor - 1.0) / accrual);
                QL_CHECK_SMALL(future.NPV() - expectedPrice, 1.0e-10);
            }
            sofr->clearFixings();
            QL_CHECK_SMALL(future.NPV() - forecastPrice, 1.0e-10);
        }
        // A stored fixing dated after the evaluation date must still be forecast.
        sofr->addFixing(nextBusinessDay, 0.09);
        OvernightIndexFuture forwardStarting(sofr, nextBusinessDay, quarterlyMaturity);
        const Real forwardFactor =
            curve->discount(nextBusinessDay) / curve->discount(quarterlyMaturity);
        const Real forwardPrice = 100.0 *
            (1.0 - (forwardFactor - 1.0) / dc.yearFraction(nextBusinessDay, quarterlyMaturity));
        QL_CHECK_SMALL(forwardStarting.NPV() - forwardPrice, 1.0e-10);
        sofr->clearFixings();
    }
}

BOOST_AUTO_TEST_CASE(testValueDateFixingBeforeForwardCurve) {
    BOOST_TEST_MESSAGE("Testing a SOFR value-date fixing before the forwarding curve starts...");

    const Date today(18, June, 2024), curveStart(20, June, 2024), maturity(18, September, 2024);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc = Actual360();
    Handle<YieldTermStructure> curve(
        ext::make_shared<FlatForward>(curveStart, 0.04, dc));
    auto sofr = ext::make_shared<Sofr>(curve);
    OvernightIndexFuture future(sofr, today, maturity);

    BOOST_CHECK_EXCEPTION(future.NPV(), Error,
                          ExpectedErrorMessage("the forwarding term structure starts on"));
    sofr->addFixing(today, 0.09);
    const Real compoundFactor =
        (1.0 + 0.09 * dc.yearFraction(today, curveStart)) / curve->discount(maturity);
    const Real expectedPrice =
        100.0 * (1.0 - (compoundFactor - 1.0) / dc.yearFraction(today, maturity));
    QL_CHECK_SMALL(future.NPV() - expectedPrice, 1.0e-10);
}

BOOST_AUTO_TEST_CASE(testPillarDates) {
    BOOST_TEST_MESSAGE("Testing pillar date support in SOFR futures helpers...");

    Date today(15, March, 2024);
    Settings::instance().evaluationDate() = today;

    Handle<Quote> price(ext::make_shared<SimpleQuote>(99.0));
    auto index = ext::make_shared<Sofr>();

    Date valueDate(20, March, 2024);
    Date maturityDate(20, June, 2024);

    // Default pillar (LastRelevantDate)
    OvernightIndexFutureRateHelper h1(price, valueDate, maturityDate, index);
    BOOST_CHECK_EQUAL(h1.pillarDate(), maturityDate);

    // maturity pillar
    OvernightIndexFutureRateHelper h2(
        price, valueDate, maturityDate, index,
        {}, RateAveraging::Compound, Pillar::MaturityDate);
    BOOST_CHECK_EQUAL(h2.pillarDate(), maturityDate);

    // Custom pillar
    Date custom(20, April, 2024);
    OvernightIndexFutureRateHelper h3(
        price, valueDate, maturityDate, index,
        {}, RateAveraging::Compound, Pillar::CustomDate, custom);
    BOOST_CHECK_EQUAL(h3.pillarDate(), custom);
    
    // Invalid custom pillar (after maturity)
    Date badCustom(20, July, 2024);
    BOOST_CHECK_EXCEPTION(
        OvernightIndexFutureRateHelper(
            price, valueDate, maturityDate, index,
            {}, RateAveraging::Compound, Pillar::CustomDate, badCustom),
        Error,
        ExpectedErrorMessage("after end of reference period"));

    // SOFR helper custom pillar
    Date sofrCustom(15, July, 2024);
    SofrFutureRateHelper sh(
        price, June, 2024, Quarterly, {},
        Pillar::CustomDate, sofrCustom);
    BOOST_CHECK_EQUAL(sh.pillarDate(), sofrCustom);
}

BOOST_AUTO_TEST_CASE(testAnalyticQuoteSensitivities) {
    BOOST_TEST_MESSAGE("Testing analytical SOFR-futures quote sensitivities...");

    Date today(15, March, 2024);
    Settings::instance().evaluationDate() = today;

    auto curve = ext::make_shared<FlatForward>(today, 0.03, Actual360());
    Handle<Quote> price(ext::make_shared<SimpleQuote>(99.0));
    Date valueDate(20, March, 2024);
    Date maturityDate(20, June, 2024);

    for (RateAveraging::Type averagingMethod :
         {RateAveraging::Compound, RateAveraging::Simple}) {
        auto helper = ext::make_shared<OvernightIndexFutureRateHelper>(
            price, valueDate, maturityDate, ext::make_shared<Sofr>(),
            Handle<Quote>(), averagingMethod);
        helper->setTermStructure(curve.get());

        ImpliedQuoteSensitivities sensitivities =
            helper->impliedQuoteSensitivitiesByCurve();
        BOOST_REQUIRE(sensitivities.available);
        BOOST_CHECK(sensitivities.incomplete.empty());

        // check the reported sensitivities against a finite difference
        // under a parallel tilt P(t) -> P(t) exp(-eps t) of the curve:
        // the predicted derivative is sum_d dQ/dP(d) * (-t_d) * P(d)
        Real predicted = 0.0;
        auto bucket = sensitivities.sensitivities.find(curve.get());
        BOOST_REQUIRE(bucket != sensitivities.sensitivities.end());
        for (const auto& [date, dQdP] : bucket->second)
            predicted += dQdP * (-curve->timeFromReference(date)) *
                         curve->discount(date, true);

        auto spread = ext::make_shared<SimpleQuote>(0.0);
        auto tilted = ext::make_shared<ZeroSpreadedTermStructure>(
            Handle<YieldTermStructure>(curve), Handle<Quote>(spread));
        tilted->enableExtrapolation();
        helper->setTermStructure(tilted.get());
        Real h = 1.0e-7;
        spread->setValue(+h);
        Real up = helper->impliedQuote();
        spread->setValue(-h);
        Real down = helper->impliedQuote();
        helper->setTermStructure(curve.get());
        Real numerical = (up - down) / (2.0 * h);
        Real tolerance = 1.0e-5 * std::max(1.0, std::fabs(numerical));
        BOOST_CHECK_MESSAGE(std::fabs(predicted - numerical) < tolerance,
                            "predicted sensitivity " << predicted <<
                            " does not match the bumped " << numerical);
    }
}

BOOST_AUTO_TEST_CASE(testOvernightIndexFutureRateHelperNotification) {
    BOOST_TEST_MESSAGE(
        "Testing that OvernightIndexRateFutureHelper is not notified during bootstrap...");
    Date today(26, October, 2018);
    Settings::instance().evaluationDate() = today;
    auto futHelper = ext::make_shared<OvernightIndexFutureRateHelper>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(97.52)),
        Date(20, March, 2019), Date(19, June, 2019), ext::make_shared<Sofr>());
    auto curve = ext::make_shared<PiecewiseYieldCurve<Discount, LogLinear> >(
        today, std::vector<ext::shared_ptr<RateHelper> >{futHelper}, Actual360());
    Flag f;
    f.registerWith(futHelper);
    curve->nodes();  // force evaluation
    BOOST_ASSERT(!f.isUp());
}

BOOST_AUTO_TEST_CASE(testHelperFuture) {
    BOOST_TEST_MESSAGE("Testing the future underlying a SOFR futures helper...");

    Date today = Date(26, October, 2018);
    Settings::instance().evaluationDate() = today;

    SofrFutureRateHelper helper(97.8175, Oct, 2018, Monthly);

    auto future = helper.future();
    BOOST_REQUIRE(future);
    BOOST_CHECK_EQUAL(future->valueDate(), Date(1, October, 2018));
    BOOST_CHECK_EQUAL(future->maturityDate(), Date(1, November, 2018));
    BOOST_CHECK_EQUAL(future->valueDate(), helper.earliestDate());
    BOOST_CHECK_EQUAL(future->overnightIndex()->name(), Sofr().name());
}

BOOST_AUTO_TEST_CASE(testForwardCurveStartingAfterEvaluationDate) {
    BOOST_TEST_MESSAGE(
        "Testing SOFR futures with a forwarding curve starting after the evaluation date...");

    Date today(18, June, 2024);
    Settings::instance().evaluationDate() = today;

    // the next business day, since June 19th is Juneteenth
    Date curveStart(20, June, 2024);
    Handle<YieldTermStructure> curve(
        ext::make_shared<FlatForward>(curveStart, 0.05, Actual360()));
    auto sofr = ext::make_shared<Sofr>(curve);
    sofr->addFixing(Date(17, June, 2024), 0.05);

    Date valueDate(17, June, 2024);
    Date maturityDate(17, July, 2024);
    OvernightIndexFuture averaged(sofr, valueDate, maturityDate, {}, RateAveraging::Simple);
    OvernightIndexFuture compounded(sofr, valueDate, maturityDate, {}, RateAveraging::Compound);

    // today's rate is neither fixed nor covered by the curve
    BOOST_CHECK_EXCEPTION(averaged.NPV(), Error,
                          ExpectedErrorMessage("the forwarding term structure starts on"));
    BOOST_CHECK_EXCEPTION(compounded.NPV(), Error,
                          ExpectedErrorMessage("the forwarding term structure starts on"));

    // once it is fixed, the curve covers the rest of the period
    sofr->addFixing(today, 0.05);
    BOOST_CHECK_NO_THROW(averaged.NPV());
    BOOST_CHECK_NO_THROW(compounded.NPV());
}

BOOST_AUTO_TEST_CASE(testHolidayEvaluationBeforeHolidayMaturity) {
    BOOST_TEST_MESSAGE(
        "Testing SOFR futures evaluated on a weekend before a holiday maturity...");

    // Saturday evaluation before a Sunday maturity; calendar.adjust(today) rolls past maturity
    Date valueDate(29, October, 2026);
    Date maturityDate(1, November, 2026);
    Date today(31, October, 2026);
    Settings::instance().evaluationDate() = today;

    Actual360 dc;
    Rate r1 = 0.03;
    Rate r2 = 0.04;
    Real expectedProd = (1.0 + r1 * dc.yearFraction(valueDate, Date(30, October, 2026))) *
                        (1.0 + r2 * dc.yearFraction(Date(30, October, 2026), maturityDate));
    Rate expectedRate = (expectedProd - 1.0) / dc.yearFraction(valueDate, maturityDate);
    Real expectedPrice = 100.0 * (1.0 - expectedRate);

    // Distinct 8% forward rate ensures erroneous back-discounting beyond maturity is caught
    Handle<YieldTermStructure> curve(ext::make_shared<FlatForward>(today, 0.08, dc));
    auto sofr = ext::make_shared<Sofr>(curve);
    sofr->addFixing(Date(29, October, 2026), r1);
    sofr->addFixing(Date(30, October, 2026), r2);

    OvernightIndexFuture compounded(sofr, valueDate, maturityDate, {}, RateAveraging::Compound);
    Real tolerance = 1.0e-12;
    BOOST_CHECK_SMALL(compounded.NPV() - expectedPrice, tolerance);

    // All fixings through maturity are known, so no forwarding curve is needed
    auto sofrNoCurve = ext::make_shared<Sofr>();
    sofrNoCurve->addFixing(Date(29, October, 2026), r1);
    sofrNoCurve->addFixing(Date(30, October, 2026), r2);
    OvernightIndexFuture compoundedNoCurve(
        sofrNoCurve, valueDate, maturityDate, {}, RateAveraging::Compound);
    BOOST_CHECK_NO_THROW(compoundedNoCurve.NPV());
    BOOST_CHECK_SMALL(compoundedNoCurve.NPV() - expectedPrice, tolerance);

    Rate expectedAvgRate =
        (r1 * dc.yearFraction(valueDate, Date(30, October, 2026)) +
         r2 * dc.yearFraction(Date(30, October, 2026), maturityDate)) /
        dc.yearFraction(valueDate, maturityDate);
    Real expectedAvgPrice = 100.0 * (1.0 - expectedAvgRate);
    OvernightIndexFuture averaged(sofrNoCurve, valueDate, maturityDate, {}, RateAveraging::Simple);
    BOOST_CHECK_SMALL(averaged.NPV() - expectedAvgPrice, tolerance);
}


BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
