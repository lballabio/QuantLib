/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Saanvi Mundra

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
#include <ql/cashflows/capflooredcoupon.hpp>
#include <ql/cashflows/iborcoupon.hpp>
#include <ql/cashflows/iborfallbackcouponpricer.hpp>
#include <ql/cashflows/stubiborcoupon.hpp>
#include <ql/indexes/ibor/chflibor.hpp>
#include <ql/indexes/ibor/gbplibor.hpp>
#include <ql/indexes/ibor/jpylibor.hpp>
#include <ql/indexes/ibor/saron.hpp>
#include <ql/indexes/ibor/sofr.hpp>
#include <ql/indexes/ibor/sonia.hpp>
#include <ql/indexes/ibor/tonar.hpp>
#include <ql/indexes/ibor/usdlibor.hpp>
#include <ql/instruments/vanillaswap.hpp>
#include <ql/pricingengines/swap/discountingswapengine.hpp>
#include <ql/termstructures/volatility/optionlet/constantoptionletvol.hpp>
#include <ql/termstructures/yield/discountcurve.hpp>
#include <ql/time/calendars/jointcalendar.hpp>
#include <ql/time/calendars/unitedstates.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <ql/time/daycounters/thirty360.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(IborFallbackCouponPricerTests)

namespace {

    const Date usdCessation(1, July, 2023);
    const Spread usd3mSpread = 0.0026161;

    // an arbitrary rate, different each day
    Rate dailyRate(const Date& d) {
        return 0.05 + 0.0001 * (d.serialNumber() % 7);
    }

    void addDailyFixings(const ext::shared_ptr<OvernightIndex>& index,
                         const Date& from, const Date& to) {
        for (Date d = from; d <= to; ++d) {
            if (index->isValidFixingDate(d))
                index->addFixing(d, dailyRate(d));
        }
    }

    // compounding written out day by day
    Real compoundedFactor(const OvernightIndex& index, const Date& start, const Date& end) {
        Real factor = 1.0;
        for (Date d = start; d < end;) {
            Date next = index.fixingCalendar().advance(d, 1, Days);
            factor *= 1.0 + dailyRate(d) * index.dayCounter().yearFraction(d, next);
            d = next;
        }
        return factor;
    }

    ext::shared_ptr<IborCoupon> makeCoupon(const ext::shared_ptr<IborIndex>& index,
                                           const Date& start) {
        Date end = index->fixingCalendar().advance(start, index->tenor(), ModifiedFollowing);
        return ext::make_shared<IborCoupon>(end, 1.0e6, start, end, index->fixingDays(), index,
                                            2.0, 0.001);
    }

}


BOOST_AUTO_TEST_CASE(testCompoundingPeriod) {
    BOOST_TEST_MESSAGE("Testing compounding periods for Ibor fallback rates...");

    auto sofr = ext::make_shared<Sofr>();
    auto sonia = ext::make_shared<Sonia>();
    auto tona = ext::make_shared<Tonar>();
    auto usd1m = ext::make_shared<USDLibor>(1 * Months);
    auto usd3m = ext::make_shared<USDLibor>(3 * Months);
    auto usd1w = ext::make_shared<USDLibor>(1 * Weeks);
    auto gbp3m = ext::make_shared<GBPLibor>(3 * Months);
    auto jpy6m = ext::make_shared<JPYLibor>(6 * Months);

    struct TestCase {
        ext::shared_ptr<OvernightIndex> overnight;
        ext::shared_ptr<IborIndex> ibor;
        Date fixing, start, end;
    };

    // dates worked out by hand from the definitions in the rule book
    const std::vector<TestCase> cases = {
        // the spot lag and the backward shift cancel out
        {sofr, usd3m, {5, July, 2023}, {5, July, 2023}, {5, October, 2023}},
        // US holiday, not a London one: spot is on the 6th, two days before is the 3rd
        {sofr, usd3m, {4, July, 2023}, {3, July, 2023}, {3, October, 2023}},
        // the end month is shorter
        {sofr, usd3m, {30, November, 2023}, {30, November, 2023}, {29, February, 2024}},
        // the end is on a Saturday at the end of the month
        {sofr, usd1m, {31, August, 2023}, {31, August, 2023}, {29, September, 2023}},
        // weekly tenors can move to the next month (March 29th, 2024 is Good Friday)
        {sofr, usd1w, {22, March, 2024}, {22, March, 2024}, {1, April, 2024}},
        // the end is on a Saturday
        {sofr, usd1m, {5, July, 2023}, {5, July, 2023}, {7, August, 2023}},
        // Good Friday 2023, for which SOFR was not published
        {sofr, usd1w, {31, March, 2023}, {31, March, 2023}, {10, April, 2023}},
        // no spot lag: the period starts two business days earlier (January 3rd was a holiday)
        {sonia, gbp3m, {4, January, 2022}, {30, December, 2021}, {30, March, 2022}},
        // first business day of the year in Tokyo was January 4th
        {tona, jpy6m, {4, January, 2022}, {4, January, 2022}, {4, July, 2022}},
    };

    for (const auto& c : cases) {
        IborFallbackCouponPricer pricer(c.overnight, 0.0, usdCessation);
        auto [start, end] = pricer.compoundingPeriod(*c.ibor, c.fixing);
        if (start != c.start || end != c.end)
            BOOST_ERROR("wrong compounding period for " << c.ibor->name() << " fixing of "
                        << c.fixing << ":\n"
                        << "    calculated: " << start << " to " << end << "\n"
                        << "    expected:   " << c.start << " to " << c.end);
    }
}

BOOST_AUTO_TEST_CASE(testFallbackRate) {
    BOOST_TEST_MESSAGE("Testing Ibor fallback rates against explicit compounding...");

    Settings::instance().evaluationDate() = Date(16, January, 2024);

    auto sofr = ext::make_shared<Sofr>();
    addDailyFixings(sofr, Date(3, July, 2023), Date(12, January, 2024));
    IborFallbackCouponPricer usdPricer(sofr, usd3mSpread, usdCessation);
    // 92 days, both rates on Actual/360
    Rate expected =
        (compoundedFactor(*sofr, Date(5, July, 2023), Date(5, October, 2023)) - 1.0) * 360 / 92 +
        usd3mSpread;
    QL_CHECK_CLOSE(usdPricer.fallbackRate(USDLibor(3 * Months), Date(5, July, 2023)), expected,
                   1e-10);

    // Tona is Actual/365 but the JPY Libor it replaces is Actual/360
    auto tona = ext::make_shared<Tonar>();
    addDailyFixings(tona, Date(4, January, 2022), Date(4, July, 2022));
    const Spread jpy6mSpread = 0.0005809;
    IborFallbackCouponPricer jpyPricer(tona, jpy6mSpread, Date(1, January, 2022));
    expected =
        (compoundedFactor(*tona, Date(4, January, 2022), Date(4, July, 2022)) - 1.0) * 360 / 181 +
        jpy6mSpread;
    QL_CHECK_CLOSE(jpyPricer.fallbackRate(JPYLibor(6 * Months), Date(4, January, 2022)), expected,
                   1e-10);
}

BOOST_AUTO_TEST_CASE(testAgainstSofrIndex) {
    BOOST_TEST_MESSAGE("Testing Ibor fallback rates against the published SOFR Index...");

    Settings::instance().evaluationDate() = Date(6, October, 2023);

    // SOFR for the third quarter of 2023; each rate applies until the next date listed
    const std::vector<std::pair<Date, Real>> changes = {
        {{3, July, 2023}, 5.06},       {{12, July, 2023}, 5.05},      {{13, July, 2023}, 5.06},
        {{14, July, 2023}, 5.05},      {{17, July, 2023}, 5.06},      {{19, July, 2023}, 5.05},
        {{20, July, 2023}, 5.06},      {{21, July, 2023}, 5.05},      {{25, July, 2023}, 5.06},
        {{27, July, 2023}, 5.31},      {{28, July, 2023}, 5.30},      {{31, July, 2023}, 5.31},
        {{2, August, 2023}, 5.30},     {{31, August, 2023}, 5.31},    {{6, September, 2023}, 5.30},
        {{7, September, 2023}, 5.31},  {{8, September, 2023}, 5.30},  {{15, September, 2023}, 5.31},
        {{20, September, 2023}, 5.30}, {{25, September, 2023}, 5.31}, {{27, September, 2023}, 5.32},
        {{28, September, 2023}, 5.31}, {{2, October, 2023}, 5.32},    {{3, October, 2023}, 5.33},
        {{4, October, 2023}, 5.32},    {{5, October, 2023}, Null<Real>()}};
    auto sofr = ext::make_shared<Sofr>();
    for (Size i = 0; i < changes.size() - 1; ++i) {
        for (Date d = changes[i].first; d < changes[i + 1].first; ++d) {
            if (sofr->isValidFixingDate(d))
                sofr->addFixing(d, changes[i].second / 100);
        }
    }

    IborFallbackCouponPricer pricer(sofr, usd3mSpread, usdCessation);
    USDLibor libor(3 * Months);

    // values of the SOFR Index published by the New York Fed
    // for the start and end of each compounding period
    struct TestCase {
        Date fixing;
        Real startIndex, endIndex;
    };
    const std::vector<TestCase> cases = {
        {{3, July, 2023}, 1.08574072, 1.10037326}, // October 3rd
        {{5, July, 2023}, 1.08604593, 1.10069881}, // October 5th
    };
    for (const auto& c : cases) {
        Rate expected = (c.endIndex / c.startIndex - 1.0) * 360 / 92 + usd3mSpread;
        // the index is published with 8 decimals
        QL_CHECK_SMALL(pricer.fallbackRate(libor, c.fixing) - expected, 1e-7);
    }
}

BOOST_AUTO_TEST_CASE(testCoupons) {
    BOOST_TEST_MESSAGE("Testing Ibor coupons before and after index cessation...");

    Settings::instance().evaluationDate() = Date(15, August, 2023);

    RelinkableHandle<YieldTermStructure> sofrCurve;
    auto sofr = ext::make_shared<Sofr>(sofrCurve);
    // no forwarding curve: it must not be needed
    auto libor = ext::make_shared<USDLibor>(3 * Months);
    libor->addFixing(Date(29, June, 2023), 0.0554);
    libor->addFixing(Date(30, June, 2023), 0.0555);

    auto pricer = ext::make_shared<IborFallbackCouponPricer>(sofr, usd3mSpread, usdCessation);

    // last Libor fixing: still used
    auto last = makeCoupon(libor, Date(4, July, 2023));
    BOOST_REQUIRE_EQUAL(last->fixingDate(), Date(30, June, 2023));
    last->setPricer(pricer);
    QL_CHECK_CLOSE(last->rate(), 2.0 * 0.0555 + 0.001, 1e-10);

    // first fallback coupon, partly accrued
    auto first = makeCoupon(libor, Date(5, July, 2023));
    BOOST_REQUIRE_EQUAL(first->fixingDate(), Date(3, July, 2023));
    first->setPricer(pricer);
    addDailyFixings(sofr, Date(3, July, 2023), Date(14, August, 2023));
    sofrCurve.linkTo(flatRate(Date(15, August, 2023), 0.053, Actual360()));

    auto expected = [&]() -> Rate {
        Real factor = compoundedFactor(*sofr, Date(3, July, 2023), Date(15, August, 2023)) /
                      sofrCurve->discount(Date(3, October, 2023));
        return 2.0 * ((factor - 1.0) * 360 / 92 + usd3mSpread) + 0.001;
    };
    Rate before = first->rate();
    QL_CHECK_CLOSE(before, expected(), 1e-10);
    QL_CHECK_CLOSE(first->amount(), 1.0e6 * before * 92 / 360, 1e-10);

    // the coupon is notified of changes in the overnight curve...
    sofrCurve.linkTo(flatRate(Date(15, August, 2023), 0.043, Actual360()));
    BOOST_CHECK(first->rate() < before - 0.005);
    QL_CHECK_CLOSE(first->rate(), expected(), 1e-10);

    // ...and of new overnight fixings
    before = first->rate();
    sofr->addFixing(Date(15, August, 2023), 0.10);
    BOOST_CHECK(first->rate() > before + 0.0001);

    // the coupon after that is entirely forecast
    auto second = makeCoupon(libor, Date(6, October, 2023));
    BOOST_REQUIRE_EQUAL(second->fixingDate(), Date(4, October, 2023));
    second->setPricer(pricer);
    Real growth = sofrCurve->discount(Date(4, October, 2023)) /
                  sofrCurve->discount(Date(4, January, 2024));
    QL_CHECK_CLOSE(second->rate(), 2.0 * ((growth - 1.0) * 360 / 92 + usd3mSpread) + 0.001, 1e-10);
}

BOOST_AUTO_TEST_CASE(testRateAvailability) {
    BOOST_TEST_MESSAGE("Testing Ibor fallback rates not available before payment...");

    Settings::instance().evaluationDate() = Date(15, January, 2024);

    auto sofr = ext::make_shared<Sofr>();
    addDailyFixings(sofr, Date(3, July, 2023), Date(12, January, 2024));
    auto saron = ext::make_shared<Saron>();
    addDailyFixings(saron, Date(29, August, 2022), Date(12, January, 2024));

    auto usd1m = ext::make_shared<USDLibor>(1 * Months);
    auto usd3m = ext::make_shared<USDLibor>(3 * Months);
    auto chf3m = ext::make_shared<CHFLibor>(3 * Months);

    Calendar london = usd3m->fixingCalendar();
    Calendar newYork = UnitedStates(UnitedStates::Settlement);

    struct TestCase {
        std::string description;
        ext::shared_ptr<OvernightIndex> overnight;
        ext::shared_ptr<IborIndex> ibor;
        Calendar paymentCalendar;
        Natural publicationLag;
        Date start, end, payment;
        // expected compounding period
        Date periodStart, periodEnd;
    };

    // expected dates worked out by hand
    const std::vector<TestCase> cases = {
        // The rate for July 5th is published on the payment date; the latest
        // published by August 3rd is the one for July 4th.
        {"weekend", sofr, usd1m, Calendar(), 1,
         {7, July, 2023}, {7, August, 2023}, {7, August, 2023},
         {3, July, 2023}, {3, August, 2023}},
        // no need for that if the payment is delayed
        {"payment lag", sofr, usd1m, Calendar(), 1,
         {7, July, 2023}, {7, August, 2023}, {9, August, 2023},
         {5, July, 2023}, {7, August, 2023}},
        // Rates are published for August 28th, although it's a holiday in London
        {"fixing holiday", sofr, usd3m, Calendar(), 1,
         {31, August, 2023}, {30, November, 2023}, {30, November, 2023},
         {28, August, 2023}, {28, November, 2023}},
        // October 9th is a holiday in New York but not in London
        {"London payment", sofr, usd3m, Calendar(), 1,
         {10, July, 2023}, {10, October, 2023}, {10, October, 2023},
         {6, July, 2023}, {6, October, 2023}},
        {"London and New York payment", sofr, usd3m, JointCalendar(london, newYork), 1,
         {10, July, 2023}, {10, October, 2023}, {10, October, 2023},
         {5, July, 2023}, {5, October, 2023}},
        // Saron is published on the same day, so the last fixing is available on November 29th
        {"same-day publication", saron, chf3m, Calendar(), 0,
         {1, September, 2022}, {1, December, 2022}, {1, December, 2022},
         {30, August, 2022}, {30, November, 2022}},
        {"next-day publication", saron, chf3m, Calendar(), 1,
         {1, September, 2022}, {1, December, 2022}, {1, December, 2022},
         {29, August, 2022}, {29, November, 2022}},
        // one-month stub paying the 3-months rate
        {"short stub", sofr, usd3m, Calendar(), 1,
         {15, September, 2023}, {16, October, 2023}, {16, October, 2023},
         {12, July, 2023}, {12, October, 2023}},
    };

    for (const auto& c : cases) {
        IborCoupon coupon(c.payment, 1.0e6, c.start, c.end, 2, c.ibor);
        coupon.setPricer(ext::make_shared<IborFallbackCouponPricer>(
            c.overnight, usd3mSpread, Date(1, January, 2022), c.paymentCalendar,
            c.publicationLag));
        Real factor = compoundedFactor(*c.overnight, c.periodStart, c.periodEnd);
        Rate expected = (factor - 1.0) * 360 / (c.periodEnd - c.periodStart) + usd3mSpread;
        if (std::fabs(coupon.rate() - expected) > 1e-12)
            BOOST_ERROR("wrong fallback rate (" << c.description << "):\n"
                        << std::setprecision(12)
                        << "    calculated: " << coupon.rate() << "\n"
                        << "    expected:   " << expected);
    }
}

BOOST_AUTO_TEST_CASE(testCurvesUsed) {
    BOOST_TEST_MESSAGE("Testing curves used by Ibor fallback pricer...");

    Date today(15, May, 2023);
    Settings::instance().evaluationDate() = today;

    Handle<YieldTermStructure> sofrCurve(flatRate(today, 0.05, Actual360()));
    // a Libor curve ending shortly after cessation
    Handle<YieldTermStructure> liborCurve(ext::make_shared<DiscountCurve>(
        std::vector<Date>{today, Date(29, September, 2023)}, std::vector<DiscountFactor>{1.0, 0.97},
        Actual360()));
    auto sofr = ext::make_shared<Sofr>(sofrCurve);
    auto libor = ext::make_shared<USDLibor>(3 * Months, liborCurve);

    // the first coupon fixes the business day before cessation, the second on that date
    IborFallbackCouponPricer pricer(sofr, usd3mSpread, Date(3, July, 2023));
    auto before = makeCoupon(libor, Date(4, July, 2023));
    auto after = makeCoupon(libor, Date(5, July, 2023));
    BOOST_REQUIRE_EQUAL(before->fixingDate(), Date(30, June, 2023));
    BOOST_REQUIRE_EQUAL(after->fixingDate(), Date(3, July, 2023));

    pricer.initialize(*after);
    Rate rate = 2.0 * pricer.fallbackRate(*libor, Date(3, July, 2023)) + 0.001;
    QL_CHECK_CLOSE(pricer.swapletRate(), rate, 1e-10);
    QL_CHECK_CLOSE(pricer.swapletPrice(),
                   rate * after->accrualPeriod() * sofrCurve->discount(after->date()), 1e-10);

    // before cessation, the Libor curve is used
    BOOST_CHECK_THROW(pricer.initialize(*before), Error);
    liborCurve->enableExtrapolation();
    pricer.initialize(*before);
    before->setPricer(ext::make_shared<BlackIborCouponPricer>());
    QL_CHECK_CLOSE(pricer.swapletRate(), before->rate(), 1e-10);
    QL_CHECK_CLOSE(pricer.swapletPrice(),
                   pricer.swapletRate() * before->accrualPeriod() *
                       liborCurve->discount(before->date()),
                   1e-10);
}

BOOST_AUTO_TEST_CASE(testSwap) {
    BOOST_TEST_MESSAGE("Testing fair rate of a swap spanning Ibor cessation...");

    Date today(15, May, 2023);
    Settings::instance().evaluationDate() = today;

    Handle<YieldTermStructure> sofrCurve(flatRate(today, 0.05, Actual360()));
    Handle<YieldTermStructure> liborCurve(flatRate(today, 0.08, Actual360()));
    auto sofr = ext::make_shared<Sofr>(sofrCurve);
    auto libor = ext::make_shared<USDLibor>(3 * Months, liborCurve);

    Date start(17, May, 2023);
    Schedule fixedSchedule = MakeSchedule()
                                 .from(start)
                                 .to(start + 2 * Years)
                                 .withFrequency(Semiannual)
                                 .withCalendar(libor->fixingCalendar())
                                 .withConvention(ModifiedFollowing);
    Schedule floatSchedule = MakeSchedule()
                                 .from(start)
                                 .to(start + 2 * Years)
                                 .withFrequency(Quarterly)
                                 .withCalendar(libor->fixingCalendar())
                                 .withConvention(ModifiedFollowing);
    VanillaSwap swap(Swap::Payer, 1.0e6, fixedSchedule, 0.05, Thirty360(Thirty360::BondBasis),
                     floatSchedule, libor, 0.0, libor->dayCounter());
    swap.setPricingEngine(ext::make_shared<DiscountingSwapEngine>(sofrCurve));

    Rate oldFairRate = swap.fairRate();
    setCouponPricer(swap.floatingLeg(), ext::make_shared<IborFallbackCouponPricer>(
                                            sofr, usd3mSpread, usdCessation));

    // compounding periods for the coupons after the first; for the fifth and sixth, the rate for
    // the fixing date of the coupon would be published one day too late for the payment
    const std::vector<std::pair<Date, Date>> periods = {
        {{15, August, 2023}, {15, November, 2023}},   {{15, November, 2023}, {15, February, 2024}},
        {{15, February, 2024}, {15, May, 2024}},      {{15, May, 2024}, {15, August, 2024}},
        {{14, August, 2024}, {14, November, 2024}},   {{13, November, 2024}, {13, February, 2025}},
        {{13, February, 2025}, {13, May, 2025}}};

    const auto& leg = swap.floatingLeg();
    BOOST_REQUIRE_EQUAL(leg.size(), periods.size() + 1);
    Real expected = 0.0;
    for (Size i = 0; i < leg.size(); ++i) {
        auto coupon = ext::dynamic_pointer_cast<IborCoupon>(leg[i]);
        Rate rate = coupon->indexFixing();
        if (i > 0) {
            auto [d1, d2] = periods[i - 1];
            rate = (sofrCurve->discount(d1) / sofrCurve->discount(d2) - 1.0) * 360 / (d2 - d1) +
                   usd3mSpread;
        }
        expected += 1.0e6 * rate * coupon->accrualPeriod() * sofrCurve->discount(coupon->date());
    }
    QL_CHECK_CLOSE(swap.floatingLegNPV(), expected, 1e-8);
    BOOST_CHECK(swap.fairRate() < oldFairRate - 0.02);
}

BOOST_AUTO_TEST_CASE(testUnsupportedCoupons) {
    BOOST_TEST_MESSAGE("Testing unsupported coupons for Ibor fallback pricer...");

    Date today(15, May, 2023);
    Settings::instance().evaluationDate() = today;

    Handle<YieldTermStructure> curve(flatRate(today, 0.05, Actual360()));
    auto libor = ext::make_shared<USDLibor>(3 * Months, curve);
    Handle<OptionletVolatilityStructure> vol(ext::make_shared<ConstantOptionletVolatility>(
        today, libor->fixingCalendar(), Following, 0.20, Actual365Fixed()));
    auto pricer = ext::make_shared<IborFallbackCouponPricer>(ext::make_shared<Sofr>(curve),
                                                             usd3mSpread, usdCessation,
                                                             Calendar(), 1, vol);

    // caps are priced as usual before cessation, but not after it
    CappedFlooredCoupon before(makeCoupon(libor, Date(15, June, 2023)), 0.05);
    before.setPricer(pricer);
    auto black = ext::make_shared<BlackIborCouponPricer>(vol);
    CappedFlooredCoupon reference(makeCoupon(libor, Date(15, June, 2023)), 0.05);
    reference.setPricer(black);
    QL_CHECK_CLOSE(before.rate(), reference.rate(), 1e-10);

    CappedFlooredCoupon after(makeCoupon(libor, Date(15, September, 2023)), 0.05);
    after.setPricer(pricer);
    BOOST_CHECK_EXCEPTION(after.rate(), Error, ExpectedErrorMessage("caps and floors"));
    CappedFlooredCoupon floored(makeCoupon(libor, Date(15, September, 2023)), Null<Rate>(), 0.05);
    floored.setPricer(pricer);
    BOOST_CHECK_EXCEPTION(floored.rate(), Error, ExpectedErrorMessage("caps and floors"));

    StubIndexSelection selection(StubIndexSelection::Interpolated,
                                 {ext::make_shared<USDLibor>(1 * Months, curve), libor});
    StubIborCoupon interpolated(Date(15, November, 2023), 1.0e6, Date(15, September, 2023),
                                Date(15, November, 2023), 2, selection);
    interpolated.setPricer(pricer);
    BOOST_CHECK_EXCEPTION(interpolated.rate(), Error, ExpectedErrorMessage("interpolated"));

    auto sofr = ext::make_shared<Sofr>(curve);
    BOOST_CHECK_THROW(IborFallbackCouponPricer({}, usd3mSpread, usdCessation), Error);
    BOOST_CHECK_THROW(IborFallbackCouponPricer(sofr, Null<Spread>(), usdCessation), Error);
    BOOST_CHECK_THROW(IborFallbackCouponPricer(sofr, usd3mSpread, Date()), Error);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
