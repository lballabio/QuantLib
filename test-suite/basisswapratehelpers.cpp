/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2021 StatPro Italia srl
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
#include <ql/cashflows/couponpricer.hpp>
#include <ql/experimental/coupons/quantocouponpricer.hpp>
#include <ql/experimental/termstructures/basisswapratehelpers.hpp>
#include <ql/experimental/termstructures/jacobian/curvejacobiangraph.hpp>
#include <ql/currencies/oceania.hpp>
#include <ql/indexes/ibor/bkbm.hpp>
#include <ql/indexes/ibor/fedfunds.hpp>
#include <ql/indexes/ibor/sofr.hpp>
#include <ql/indexes/ibor/usdlibor.hpp>
#include <ql/cashflows/iborcoupon.hpp>
#include <ql/cashflows/overnightindexedcoupon.hpp>
#include <ql/instruments/swap.hpp>
#include <ql/pricingengines/swap/discountingswapengine.hpp>
#include <ql/termstructures/volatility/optionlet/constantoptionletvol.hpp>
#include <ql/termstructures/yield/piecewiseyieldcurve.hpp>
#include <ql/termstructures/yield/ratehelpers.hpp>
#include <ql/termstructures/yield/zerospreadedtermstructure.hpp>
#include <ql/time/calendars/newzealand.hpp>
#include <ql/time/calendars/unitedstates.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(BasisSwapRateHelpersTests)

struct BasisSwapQuote {
    Integer n;
    TimeUnit units;
    Spread basis;
};

void checkAnalyticQuoteSensitivities(
        const std::vector<ext::shared_ptr<RateHelper>>& helpers,
        const ext::shared_ptr<YieldTermStructure>& curve,
        const char* helperType,
        bool expectComplete = true) {
    for (Size i = 0; i < helpers.size(); ++i) {
        ImpliedQuoteSensitivities sensitivities =
            helpers[i]->impliedQuoteSensitivitiesByCurve();
        BOOST_REQUIRE_MESSAGE(
            sensitivities.available,
            helperType << " helper " << i
                       << " did not provide analytical sensitivities");
        if (expectComplete) {
            BOOST_CHECK_MESSAGE(
                sensitivities.incomplete.empty(),
                helperType << " helper " << i
                           << " reported incomplete sensitivities");

            // validate the own-curve bucket against a finite-difference
            // tilt: replace the curve C the helper is seated on by
            // C*exp(-eps*t), whose derivative at eps=0 the reported
            // sensitivities predict as sum of dQ/dP(d) * (-t(d)) * P(d)
            BOOST_REQUIRE(helpers[i]->isLinkedTo(*curve));
            Real predicted = 0.0;
            auto bucket = sensitivities.sensitivities.find(curve.get());
            if (bucket != sensitivities.sensitivities.end())
                for (const auto& [date, dQdP] : bucket->second)
                    predicted += dQdP * (-curve->timeFromReference(date)) *
                                 curve->discount(date, true);
            auto spread = ext::make_shared<SimpleQuote>(0.0);
            auto tilted = ext::make_shared<ZeroSpreadedTermStructure>(
                Handle<YieldTermStructure>(curve), Handle<Quote>(spread));
            tilted->enableExtrapolation();
            helpers[i]->setTermStructure(tilted.get());
            Real h = 1.0e-7;
            spread->setValue(+h);
            Real up = helpers[i]->impliedQuote();
            spread->setValue(-h);
            Real down = helpers[i]->impliedQuote();
            spread->setValue(0.0);
            helpers[i]->setTermStructure(curve.get());
            Real numerical = (up - down) / (2.0 * h);
            BOOST_CHECK_MESSAGE(
                std::fabs(predicted - numerical) <
                    1.0e-5 * std::max(1.0, std::fabs(numerical)),
                helperType << " helper " << i
                           << " own-curve sensitivity " << predicted
                           << " does not match finite difference "
                           << numerical);
        } else {
            BOOST_CHECK_MESSAGE(
                sensitivities.incomplete.size() == 1,
                helperType << " helper " << i
                           << " did not report exactly one incomplete curve");
        }
    }
}

void testIborIborBootstrap(bool bootstrapBaseCurve, Integer paymentLag = 0) {
    std::vector<BasisSwapQuote> quotes = {
        { 1, Years,  0.0010 },
        { 2, Years,  0.0012 },
        { 3, Years,  0.0015 },
        { 5, Years,  0.0015 },
        { 8, Years,  0.0018 },
        { 10, Years, 0.0020 },
        { 15, Years, 0.0021 },
        { 20, Years, 0.0021 },
    };

    auto settlementDays = 2;
    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    auto convention = Following;
    auto endOfMonth = false;

    Handle<YieldTermStructure> knownForecastCurve(flatRate(0.01, Actual365Fixed()));
    Handle<YieldTermStructure> discountCurve(flatRate(0.005, Actual365Fixed()));

    ext::shared_ptr<IborIndex> baseIndex, otherIndex;

    if (bootstrapBaseCurve) {
        baseIndex = ext::make_shared<USDLibor>(3 * Months);
        otherIndex = ext::make_shared<USDLibor>(6 * Months, knownForecastCurve);
    } else {
        baseIndex = ext::make_shared<USDLibor>(3 * Months, knownForecastCurve);
        otherIndex = ext::make_shared<USDLibor>(6 * Months);
    }

    std::vector<ext::shared_ptr<RateHelper>> helpers;
    for (auto q : quotes) {
        auto h = ext::make_shared<IborIborBasisSwapRateHelper>(
                Handle<Quote>(ext::make_shared<SimpleQuote>(q.basis)),
                Period(q.n, q.units), settlementDays, calendar, convention, endOfMonth,
                baseIndex, otherIndex, discountCurve, bootstrapBaseCurve, std::nullopt,
                DateGeneration::Backward, paymentLag);
        helpers.push_back(h);
    }

    auto bootstrappedCurve = ext::make_shared<PiecewiseYieldCurve<ZeroYield, Linear>>
        (0, calendar, helpers, Actual365Fixed());
    bootstrappedCurve->discount(helpers.back()->pillarDate());
    checkAnalyticQuoteSensitivities(helpers, bootstrappedCurve, "ibor-ibor basis swap");

    Date today = Settings::instance().evaluationDate();
    Date spot = calendar.advance(today, settlementDays, Days);

    if (bootstrapBaseCurve) {
        baseIndex = ext::make_shared<USDLibor>(3 * Months, Handle<YieldTermStructure>(bootstrappedCurve));
        otherIndex = ext::make_shared<USDLibor>(6 * Months, knownForecastCurve);
    } else {
        baseIndex = ext::make_shared<USDLibor>(3 * Months, knownForecastCurve);
        otherIndex = ext::make_shared<USDLibor>(6 * Months, Handle<YieldTermStructure>(bootstrappedCurve));
    }

    for (auto q : quotes) {
        // create swaps and check they're fair
        Date maturity = spot + Period(q.n, q.units);

        Schedule s1 =
            MakeSchedule()
            .from(spot).to(maturity)
            .withTenor(baseIndex->tenor())
            .withCalendar(calendar)
            .withConvention(convention)
            .withRule(DateGeneration::Backward);
        Leg leg1 = IborLeg(s1, baseIndex)
            .withSpreads(q.basis)
            .withNotionals(100.0)
            .withPaymentLag(paymentLag);

        Schedule s2 =
            MakeSchedule()
            .from(spot).to(maturity)
            .withTenor(otherIndex->tenor())
            .withCalendar(calendar)
            .withConvention(convention)
            .withRule(DateGeneration::Backward);
        Leg leg2 = IborLeg(s2, otherIndex)
            .withNotionals(100.0)
            .withPaymentLag(paymentLag);

        Swap swap(leg1, leg2);
        swap.setPricingEngine(ext::make_shared<DiscountingSwapEngine>(discountCurve));

        Real NPV = swap.NPV();
        Real tolerance = 1e-8;
        if (std::fabs(NPV) > tolerance) {
            BOOST_ERROR("Failed to price fair " << q.n << "-year(s) swap:"
                        << "\n    calculated: " << NPV);
        }
    }
}

void testOvernightIborBootstrap(bool externalDiscountCurve,
                                bool bootstrapBaseCurve = false,
                                Integer paymentLag = 0,
                                bool linkDiscountCurveAfterConstruction = false,
                                RateAveraging::Type averagingMethod = RateAveraging::Compound,
                                bool telescopicValueDates = false) {
    std::vector<BasisSwapQuote> quotes = {
        { 1, Years,  0.0010 },
        { 2, Years,  0.0012 },
        { 3, Years,  0.0015 },
        { 5, Years,  0.0015 },
        { 8, Years,  0.0018 },
        { 10, Years, 0.0020 },
        { 15, Years, 0.0021 },
        { 20, Years, 0.0021 },
    };

    auto settlementDays = 2;
    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    auto convention = Following;
    auto endOfMonth = false;

    Handle<YieldTermStructure> knownForecastCurve(flatRate(0.01, Actual365Fixed()));

    RelinkableHandle<YieldTermStructure> discountCurve;
    if (externalDiscountCurve && !linkDiscountCurveAfterConstruction)
        discountCurve.linkTo(flatRate(0.005, Actual365Fixed()));

    ext::shared_ptr<OvernightIndex> baseIndex;
    ext::shared_ptr<IborIndex> otherIndex;

    if (bootstrapBaseCurve) {
        baseIndex = ext::make_shared<Sofr>();
        otherIndex = ext::make_shared<USDLibor>(6 * Months, knownForecastCurve);
    } else {
        baseIndex = ext::make_shared<Sofr>(knownForecastCurve);
        otherIndex = ext::make_shared<USDLibor>(6 * Months);
    }

    std::vector<ext::shared_ptr<RateHelper>> helpers;
    for (auto q : quotes) {
        auto h = ext::make_shared<OvernightIborBasisSwapRateHelper>(
                Handle<Quote>(ext::make_shared<SimpleQuote>(q.basis)),
                Period(q.n, q.units), settlementDays, calendar, convention, endOfMonth,
                baseIndex, otherIndex, discountCurve, bootstrapBaseCurve, paymentLag,
                std::nullopt, std::nullopt, DateGeneration::Backward, averagingMethod,
                telescopicValueDates);
        helpers.push_back(h);
    }

    auto bootstrappedCurve = ext::make_shared<PiecewiseYieldCurve<ZeroYield, Linear>>
        (0, calendar, helpers, Actual365Fixed());

    if (linkDiscountCurveAfterConstruction) {
        bootstrappedCurve->discount(helpers.back()->pillarDate());
        discountCurve.linkTo(flatRate(0.005, Actual365Fixed()));
    }

    Date today = Settings::instance().evaluationDate();
    Date spot = calendar.advance(today, settlementDays, Days);

    if (bootstrapBaseCurve) {
        baseIndex = ext::make_shared<Sofr>(Handle<YieldTermStructure>(bootstrappedCurve));
        otherIndex = ext::make_shared<USDLibor>(6 * Months, knownForecastCurve);
    } else {
        baseIndex = ext::make_shared<Sofr>(knownForecastCurve);
        otherIndex = ext::make_shared<USDLibor>(6 * Months, Handle<YieldTermStructure>(bootstrappedCurve));
    }

    for (auto q : quotes) {
        // create swaps and check they're fair
        Date maturity = spot + Period(q.n, q.units);

        Schedule s =
            MakeSchedule()
            .from(spot).to(maturity)
            .withTenor(otherIndex->tenor())
            .withCalendar(calendar)
            .withConvention(convention)
            .withRule(DateGeneration::Backward);

        Leg leg1 = OvernightLeg(s, baseIndex)
            .withSpreads(q.basis)
            .withNotionals(100.0)
            .withPaymentLag(paymentLag)
            .withTelescopicValueDates(
                telescopicValueDates && averagingMethod == RateAveraging::Compound)
            .withAveragingMethod(averagingMethod);
        Leg leg2 = IborLeg(s, otherIndex)
            .withNotionals(100.0)
            .withPaymentLag(paymentLag);

        Swap swap(leg1, leg2);
        if (externalDiscountCurve) {
            swap.setPricingEngine(ext::make_shared<DiscountingSwapEngine>(discountCurve));
        } else {
            swap.setPricingEngine(ext::make_shared<DiscountingSwapEngine>(
                                                                          Handle<YieldTermStructure>(bootstrappedCurve)));
        }

        Real NPV = swap.NPV();
        Real tolerance = 1e-8;
        if (std::fabs(NPV) > tolerance) {
            BOOST_ERROR("Failed to price fair " << q.n << "-year(s) swap:"
                        << "\n    calculated: " << NPV);
        }
    }
}

void testOvernightOvernightBootstrap(bool externalDiscountCurve,
                                     bool bootstrapBaseCurve,
                                     bool linkDiscountCurveAfterConstruction = false,
                                     RateAveraging::Type baseAveragingMethod =
                                         RateAveraging::Simple,
                                     RateAveraging::Type otherAveragingMethod =
                                         RateAveraging::Compound) {
    std::vector<BasisSwapQuote> quotes = {
        { 1, Years, 0.0008 },
        { 2, Years, 0.0010 },
        { 3, Years, 0.0011 },
        { 5, Years, 0.0013 },
        { 10, Years, 0.0015 },
    };

    auto settlementDays = 2;
    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    auto convention = Following;
    auto endOfMonth = false;
    auto paymentLag = 2;
    auto paymentFrequency = Quarterly;

    Handle<YieldTermStructure> knownForecastCurve(flatRate(0.01, Actual365Fixed()));

    RelinkableHandle<YieldTermStructure> discountCurve;
    if (externalDiscountCurve && !linkDiscountCurveAfterConstruction)
        discountCurve.linkTo(flatRate(0.005, Actual365Fixed()));

    ext::shared_ptr<OvernightIndex> baseIndex, otherIndex;
    if (bootstrapBaseCurve) {
        baseIndex = ext::make_shared<FedFunds>();
        otherIndex = ext::make_shared<Sofr>(knownForecastCurve);
    } else {
        baseIndex = ext::make_shared<FedFunds>(knownForecastCurve);
        otherIndex = ext::make_shared<Sofr>();
    }

    std::vector<ext::shared_ptr<OvernightOvernightBasisSwapRateHelper>> basisHelpers;
    std::vector<ext::shared_ptr<RateHelper>> helpers;
    for (auto q : quotes) {
        auto h = ext::make_shared<OvernightOvernightBasisSwapRateHelper>(
            Handle<Quote>(ext::make_shared<SimpleQuote>(q.basis)),
            Period(q.n, q.units), settlementDays, calendar, convention, endOfMonth,
            baseIndex, otherIndex, discountCurve, bootstrapBaseCurve, paymentLag,
            paymentFrequency, baseAveragingMethod, otherAveragingMethod);
        basisHelpers.push_back(h);
        helpers.push_back(h);
    }

    auto firstBaseCoupon = ext::dynamic_pointer_cast<OvernightIndexedCoupon>(
        basisHelpers.front()->swap()->leg(0).front());
    auto firstOtherCoupon = ext::dynamic_pointer_cast<OvernightIndexedCoupon>(
        basisHelpers.front()->swap()->leg(1).front());
    BOOST_REQUIRE(firstBaseCoupon);
    BOOST_REQUIRE(firstOtherCoupon);
    BOOST_CHECK_EQUAL(firstBaseCoupon->averagingMethod(), baseAveragingMethod);
    BOOST_CHECK_EQUAL(firstOtherCoupon->averagingMethod(), otherAveragingMethod);
    BOOST_CHECK_EQUAL(basisHelpers.front()->swap()->leg(0).size(), 4);
    BOOST_CHECK_EQUAL(basisHelpers.front()->swap()->leg(1).size(), 4);

    auto bootstrappedCurve = ext::make_shared<PiecewiseYieldCurve<ZeroYield, Linear>>(
        0, calendar, helpers, Actual365Fixed());
    Handle<YieldTermStructure> bootstrappedCurveHandle(bootstrappedCurve);

    if (linkDiscountCurveAfterConstruction) {
        bootstrappedCurve->discount(basisHelpers.back()->pillarDate());
        discountCurve.linkTo(flatRate(0.005, Actual365Fixed()));
    }

    bootstrappedCurve->discount(basisHelpers.back()->pillarDate());
    bool expectComplete = baseAveragingMethod == RateAveraging::Compound &&
                          otherAveragingMethod == RateAveraging::Compound;
    checkAnalyticQuoteSensitivities(
        helpers, bootstrappedCurve, "overnight-overnight basis swap", expectComplete);

    if (bootstrapBaseCurve) {
        baseIndex = ext::make_shared<FedFunds>(bootstrappedCurveHandle);
        otherIndex = ext::make_shared<Sofr>(knownForecastCurve);
    } else {
        baseIndex = ext::make_shared<FedFunds>(knownForecastCurve);
        otherIndex = ext::make_shared<Sofr>(bootstrappedCurveHandle);
    }

    Date today = Settings::instance().evaluationDate();
    Date spot = calendar.advance(today, settlementDays, Days);

    for (Size i = 0; i < quotes.size(); ++i) {
        const auto& q = quotes[i];
        Date maturity = calendar.advance(spot, q.n, q.units, convention);

        Schedule schedule =
            MakeSchedule().from(spot).to(maturity)
            .withFrequency(paymentFrequency)
            .withCalendar(calendar)
            .withConvention(convention)
            .withRule(DateGeneration::Forward);

        Leg baseLeg = OvernightLeg(schedule, baseIndex)
            .withNotionals(100.0)
            .withSpreads(q.basis)
            .withPaymentLag(paymentLag)
            .withAveragingMethod(baseAveragingMethod);
        Leg otherLeg = OvernightLeg(schedule, otherIndex)
            .withNotionals(100.0)
            .withPaymentLag(paymentLag)
            .withAveragingMethod(otherAveragingMethod);

        Swap swap(baseLeg, otherLeg);
        swap.setPricingEngine(ext::make_shared<DiscountingSwapEngine>(
            externalDiscountCurve ? discountCurve : bootstrappedCurveHandle));

        Real tolerance = 1e-8;
        QL_CHECK_SMALL(swap.NPV(), tolerance);
        QL_CHECK_SMALL(basisHelpers[i]->impliedQuote() - q.basis, tolerance);
    }
}


BOOST_AUTO_TEST_CASE(testIborIborBaseCurveBootstrap) {
    BOOST_TEST_MESSAGE("Testing IBOR-IBOR basis-swap rate helpers (base curve bootstrap)...");

    testIborIborBootstrap(true);
}

BOOST_AUTO_TEST_CASE(testIborIborOtherCurveBootstrap) {
    BOOST_TEST_MESSAGE("Testing IBOR-IBOR basis-swap rate helpers (other curve bootstrap)...");

    testIborIborBootstrap(false);
}

BOOST_AUTO_TEST_CASE(testIborIborBootstrapWithPaymentLag) {
    BOOST_TEST_MESSAGE("Testing IBOR-IBOR basis-swap rate helpers with payment lag...");

    testIborIborBootstrap(true, 2);
    testIborIborBootstrap(false, 2);
}

BOOST_AUTO_TEST_CASE(testBasisSwapRateHelpersRejectNullIndexes) {
    BOOST_TEST_MESSAGE("Testing basis-swap rate helpers with null indexes...");

    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    Handle<YieldTermStructure> curve(flatRate(0.01, Actual365Fixed()));
    Handle<Quote> basis(ext::make_shared<SimpleQuote>(0.0010));
    auto overnightIndex = ext::make_shared<Sofr>(curve);
    auto iborIndex = ext::make_shared<USDLibor>(3 * Months, curve);
    ext::shared_ptr<OvernightIndex> nullOvernightIndex;
    ext::shared_ptr<IborIndex> nullIborIndex;

    auto makeIborIborHelper = [&](const ext::shared_ptr<IborIndex>& baseIndex,
                                  const ext::shared_ptr<IborIndex>& otherIndex) {
        return ext::make_shared<IborIborBasisSwapRateHelper>(
            basis, 2 * Years, 2, calendar, Following, false, baseIndex, otherIndex,
            curve, false);
    };
    auto makeOvernightIborHelper = [&](const ext::shared_ptr<OvernightIndex>& baseIndex,
                                       const ext::shared_ptr<IborIndex>& otherIndex) {
        return ext::make_shared<OvernightIborBasisSwapRateHelper>(
            basis, 2 * Years, 2, calendar, Following, false, baseIndex, otherIndex,
            curve, false);
    };

    BOOST_CHECK_EXCEPTION(makeIborIborHelper(nullIborIndex, iborIndex), Error,
        ExpectedErrorMessage("null base ibor index"));
    BOOST_CHECK_EXCEPTION(makeIborIborHelper(iborIndex, nullIborIndex), Error,
        ExpectedErrorMessage("null other ibor index"));
    BOOST_CHECK_EXCEPTION(makeOvernightIborHelper(nullOvernightIndex, iborIndex), Error,
        ExpectedErrorMessage("null base overnight index"));
    BOOST_CHECK_EXCEPTION(makeOvernightIborHelper(overnightIndex, nullIborIndex), Error,
        ExpectedErrorMessage("null other ibor index"));
}

BOOST_AUTO_TEST_CASE(testIborIborIndexedCouponOverride) {
    BOOST_TEST_MESSAGE("Testing the indexed-coupon override for IBOR-IBOR basis-swap rate helpers...");

    struct IborCouponSettingsRestorer {  // NOLINT(cppcoreguidelines-special-member-functions)
        bool initiallyUsingAtParCoupons = IborCoupon::Settings::instance().usingAtParCoupons();
        ~IborCouponSettingsRestorer() {
            if (initiallyUsingAtParCoupons)
                IborCoupon::Settings::instance().createAtParCoupons();
            else
                IborCoupon::Settings::instance().createIndexedCoupons();
        }
    } settingsRestorer;

    // spot is the last UK business day of the month, so the end-of-month rule
    // of the index makes the two dates below differ; other dates may not
    Settings::instance().evaluationDate() = Date(27, January, 2010);
    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    Handle<YieldTermStructure> curve(flatRate(0.01, Actual365Fixed()));
    auto baseIndex = ext::make_shared<USDLibor>(3 * Months, curve);
    auto otherIndex = ext::make_shared<USDLibor>(6 * Months, curve);
    Handle<Quote> basis(ext::make_shared<SimpleQuote>(0.0010));

    // each helper is built against the opposite global setting, so the checks
    // below can only pass if the override wins
    IborCoupon::Settings::instance().createAtParCoupons();
    IborIborBasisSwapRateHelper indexedHelper(basis, 2 * Years, 2, calendar, Following, false,
                                               baseIndex, otherIndex, curve, false, true);

    IborCoupon::Settings::instance().createIndexedCoupons();
    IborIborBasisSwapRateHelper atParHelper(basis, 2 * Years, 2, calendar, Following, false,
                                            baseIndex, otherIndex, curve, false, false);

    for (Size i = 0; i < 2; ++i) {
        auto indexedCoupon =
            ext::dynamic_pointer_cast<IborCoupon>(indexedHelper.swap()->leg(i).front());
        auto atParCoupon = ext::dynamic_pointer_cast<IborCoupon>(atParHelper.swap()->leg(i).front());
        BOOST_REQUIRE(indexedCoupon);
        BOOST_REQUIRE(atParCoupon);
        BOOST_CHECK_EQUAL(indexedCoupon->fixingEndDate(), indexedCoupon->fixingMaturityDate());
        BOOST_CHECK_NE(atParCoupon->fixingEndDate(), atParCoupon->fixingMaturityDate());
    }
}

BOOST_AUTO_TEST_CASE(testOvernightIborDifferentPaymentFrequencies) {
    BOOST_TEST_MESSAGE(
        "Testing overnight-IBOR basis-swap rate helpers with different payment frequencies...");

    Settings::instance().evaluationDate() = Date(27, January, 2010);
    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    Handle<YieldTermStructure> curve(flatRate(0.01, Actual365Fixed()));
    auto overnightIndex = ext::make_shared<Sofr>(curve);
    auto iborIndex = ext::make_shared<USDLibor>(3 * Months, curve);

    // the overnight leg pays annually, the ibor leg at the tenor of its index
    OvernightIborBasisSwapRateHelper helper(
        Handle<Quote>(ext::make_shared<SimpleQuote>(0.0010)), 2 * Years, 2, calendar, Following,
        false, overnightIndex, iborIndex, curve, false, 0, Annual);
    OvernightIborBasisSwapRateHelper zeroCouponHelper(
        Handle<Quote>(ext::make_shared<SimpleQuote>(0.0010)), 2 * Years, 2, calendar, Following,
        false, overnightIndex, iborIndex, curve, false, 0, NoFrequency);

    BOOST_CHECK_EQUAL(helper.swap()->leg(0).size(), 2);
    BOOST_CHECK_EQUAL(helper.swap()->leg(1).size(), 8);
    BOOST_CHECK_EQUAL(zeroCouponHelper.swap()->leg(0).size(), 1);
    BOOST_CHECK_EQUAL(zeroCouponHelper.swap()->leg(1).size(), 8);
}

BOOST_AUTO_TEST_CASE(testOvernightIborIndexedCouponOverride) {
    BOOST_TEST_MESSAGE(
        "Testing the indexed-coupon override for overnight-IBOR basis-swap rate helpers...");

    struct IborCouponSettingsRestorer {  // NOLINT(cppcoreguidelines-special-member-functions)
        bool initiallyUsingAtParCoupons = IborCoupon::Settings::instance().usingAtParCoupons();
        ~IborCouponSettingsRestorer() {
            if (initiallyUsingAtParCoupons)
                IborCoupon::Settings::instance().createAtParCoupons();
            else
                IborCoupon::Settings::instance().createIndexedCoupons();
        }
    } settingsRestorer;

    // see testIborIborIndexedCouponOverride for the choice of date
    Settings::instance().evaluationDate() = Date(27, January, 2010);
    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    Handle<YieldTermStructure> curve(flatRate(0.01, Actual365Fixed()));
    auto overnightIndex = ext::make_shared<Sofr>(curve);
    auto iborIndex = ext::make_shared<USDLibor>(3 * Months, curve);
    Handle<Quote> basis(ext::make_shared<SimpleQuote>(0.0010));

    IborCoupon::Settings::instance().createAtParCoupons();
    OvernightIborBasisSwapRateHelper indexedHelper(basis, 2 * Years, 2, calendar, Following, false,
                                                   overnightIndex, iborIndex, curve, false, 0,
                                                   Annual, true);

    IborCoupon::Settings::instance().createIndexedCoupons();
    OvernightIborBasisSwapRateHelper atParHelper(basis, 2 * Years, 2, calendar, Following, false,
                                                 overnightIndex, iborIndex, curve, false, 0, Annual,
                                                 false);

    auto indexedCoupon =
        ext::dynamic_pointer_cast<IborCoupon>(indexedHelper.swap()->leg(1).front());
    auto atParCoupon = ext::dynamic_pointer_cast<IborCoupon>(atParHelper.swap()->leg(1).front());
    BOOST_REQUIRE(indexedCoupon);
    BOOST_REQUIRE(atParCoupon);
    BOOST_CHECK_EQUAL(indexedCoupon->fixingEndDate(), indexedCoupon->fixingMaturityDate());
    BOOST_CHECK_NE(atParCoupon->fixingEndDate(), atParCoupon->fixingMaturityDate());
}

BOOST_AUTO_TEST_CASE(testOvernightIborDateGenerationRule) {
    BOOST_TEST_MESSAGE(
        "Testing the date-generation rule of overnight-IBOR basis-swap rate helpers...");

    Settings::instance().evaluationDate() = Date(27, January, 2010);
    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    Handle<YieldTermStructure> curve(flatRate(0.01, Actual365Fixed()));
    auto overnightIndex = ext::make_shared<Sofr>(curve);
    // an annual index, so that both legs have the same stub
    auto iborIndex = ext::make_shared<USDLibor>(1 * Years, curve);
    Handle<Quote> basis(ext::make_shared<SimpleQuote>(0.0010));

    Date spot = calendar.advance(Settings::instance().evaluationDate(), 2, Days);

    // 18M against an annual frequency leaves a six-month stub
    OvernightIborBasisSwapRateHelper backwardHelper(
        basis, 18 * Months, 2, calendar, Following, false, overnightIndex, iborIndex, curve, false,
        0, Annual, std::nullopt, DateGeneration::Backward);

    OvernightIborBasisSwapRateHelper forwardHelper(
        basis, 18 * Months, 2, calendar, Following, false, overnightIndex, iborIndex, curve, false,
        0, Annual, std::nullopt, DateGeneration::Forward);

    auto firstAccrualEnd = [](const OvernightIborBasisSwapRateHelper& h, Size leg) {
        return ext::dynamic_pointer_cast<Coupon>(h.swap()->leg(leg).front())->accrualEndDate();
    };

    for (Size i = 0; i < 2; ++i) {
        BOOST_CHECK_EQUAL(backwardHelper.swap()->leg(i).size(), 2);
        BOOST_CHECK_EQUAL(forwardHelper.swap()->leg(i).size(), 2);
        BOOST_CHECK_EQUAL(firstAccrualEnd(backwardHelper, i),
                          calendar.adjust(spot + 6 * Months, Following));
        BOOST_CHECK_EQUAL(firstAccrualEnd(forwardHelper, i),
                          calendar.adjust(spot + 1 * Years, Following));
    }

    Date expectedMaturity = calendar.adjust(spot + 18 * Months, Following);
    BOOST_CHECK_EQUAL(backwardHelper.maturityDate(), expectedMaturity);
    BOOST_CHECK_EQUAL(forwardHelper.maturityDate(), expectedMaturity);
}

BOOST_AUTO_TEST_CASE(testOvernightIborBootstrapWithoutDiscountCurve) {
    BOOST_TEST_MESSAGE("Testing overnight-IBOR basis-swap rate helpers...");

    testOvernightIborBootstrap(false);
}

BOOST_AUTO_TEST_CASE(testOvernightIborBootstrapWithDiscountCurve) {
    BOOST_TEST_MESSAGE("Testing overnight-IBOR basis-swap rate helpers with external discount curve...");

    testOvernightIborBootstrap(true);
}

BOOST_AUTO_TEST_CASE(testOvernightIborBootstrapWithLateLinkedDiscountCurve) {
    BOOST_TEST_MESSAGE("Testing overnight-IBOR basis-swap rate helpers with a "
                       "late-linked discount curve...");

    testOvernightIborBootstrap(true, false, 0, true);
}

BOOST_AUTO_TEST_CASE(testOvernightIborBaseCurveBootstrapWithoutDiscountCurve) {
    BOOST_TEST_MESSAGE("Testing overnight-IBOR basis-swap rate helpers (base curve bootstrap)...");

    testOvernightIborBootstrap(false, true);
}

BOOST_AUTO_TEST_CASE(testOvernightIborBaseCurveBootstrapWithDiscountCurve) {
    BOOST_TEST_MESSAGE("Testing overnight-IBOR basis-swap rate helpers "
                       "(base curve bootstrap with external discount curve)...");

    testOvernightIborBootstrap(true, true);
}

BOOST_AUTO_TEST_CASE(testOvernightIborBootstrapWithPaymentLag) {
    BOOST_TEST_MESSAGE("Testing overnight-IBOR basis-swap rate helpers with payment lag...");

    testOvernightIborBootstrap(false, false, 2);
    testOvernightIborBootstrap(true, false, 2);
    testOvernightIborBootstrap(false, true, 2);
    testOvernightIborBootstrap(true, true, 2);
}

BOOST_AUTO_TEST_CASE(testOvernightIborStubIndexBootstrap) {
    BOOST_TEST_MESSAGE(
        "Testing overnight-IBOR bootstrap with an interpolated stub on the ibor leg...");

    auto calendar = NewZealand();

    Handle<YieldTermStructure> shortForecastCurve(flatRate(0.02, Actual365Fixed()));
    Handle<YieldTermStructure> iborForecastCurve(flatRate(0.04, Actual365Fixed()));

    auto overnight = ext::make_shared<OvernightIndex>(
        "Nzionia", 0, NZDCurrency(), calendar, Actual365Fixed());
    auto bkbm1m = ext::make_shared<Bkbm1M>(shortForecastCurve);
    auto bkbm3m = ext::make_shared<Bkbm3M>(iborForecastCurve);

    StubIndexSelection stubIndexSelection{StubIndexSelection::Interpolated, {bkbm1m, bkbm3m}};

    auto makeHelper = [&](Spread basis, const Period& tenor, const StubIndexSelection& selection) {
        return ext::make_shared<OvernightIborBasisSwapRateHelper>(
            makeQuoteHandle(basis), tenor, 0, calendar, ModifiedFollowing, false,
            overnight, bkbm3m, Handle<YieldTermStructure>(),
            true,  // bootstrap the overnight curve; the ibor leg is exogenous
            0, std::nullopt, true, DateGeneration::Backward, RateAveraging::Compound,
            false, false, selection);
    };

    std::vector<ext::shared_ptr<RateHelper>> helpers = {
        makeHelper(10e-4, 6 * Months, stubIndexSelection),
        makeHelper(12e-4, 8 * Months, stubIndexSelection),
        makeHelper(15e-4, 1 * Years, stubIndexSelection)};

    // the 8M helper's backward quarterly ibor schedule has a broken front period
    auto stubHelper = ext::dynamic_pointer_cast<OvernightIborBasisSwapRateHelper>(helpers[1]);
    auto stubCoupon =
        ext::dynamic_pointer_cast<StubIborCoupon>(stubHelper->swap()->leg(1).front());
    BOOST_REQUIRE(stubCoupon);

    const Date fixingDate = stubCoupon->fixingDate();
    const Date valueDate = stubCoupon->accrualStartDate();
    const Date target = stubCoupon->accrualEndDate();
    const Date shortMaturity = bkbm1m->maturityDate(valueDate);
    const Date longMaturity = bkbm3m->maturityDate(valueDate);
    BOOST_REQUIRE(shortMaturity < target && target < longMaturity);
    const Real weight = Real(target - shortMaturity) / Real(longMaturity - shortMaturity);
    const Rate expected = bkbm1m->fixing(fixingDate) +
        (bkbm3m->fixing(fixingDate) - bkbm1m->fixing(fixingDate)) * weight;
    QL_CHECK_SMALL(stubCoupon->indexFixing() - expected, 1e-14);

    auto curve = ext::make_shared<PiecewiseYieldCurve<Discount, LogLinear>>(
        0, calendar, helpers, Actual365Fixed());
    curve->discount(1.0);
    for (const auto& h : helpers)
        QL_CHECK_SMALL(h->impliedQuote() - h->quote()->value(), 1e-10);

    checkAnalyticQuoteSensitivities(helpers, curve, "overnight-ibor basis swap with stub");

    // the selection is rejected when the ibor forecast curve is the one being bootstrapped
    auto overnightWithCurve = ext::make_shared<OvernightIndex>(
        "Nzionia", 0, NZDCurrency(), calendar, Actual365Fixed(), shortForecastCurve);
    BOOST_CHECK_EXCEPTION(
        auto rejected = ext::make_shared<OvernightIborBasisSwapRateHelper>(
            makeQuoteHandle(10e-4), 8 * Months, 0, calendar, ModifiedFollowing, false,
            overnightWithCurve, bkbm3m, Handle<YieldTermStructure>(), false, 0,
            std::nullopt, true, DateGeneration::Backward, RateAveraging::Compound,
            false, false, stubIndexSelection),
        Error,
        ExpectedErrorMessage("stub index conventions are not supported on the leg whose forecast curve is being bootstrapped"));
}

BOOST_AUTO_TEST_CASE(testAdjustedIborCouponSensitivities) {
    BOOST_TEST_MESSAGE("Testing basis helper sensitivities with adjusted Ibor coupon fixings...");

    const Date today(6, January, 2025);
    Settings::instance().evaluationDate() = today;
    const NewZealand calendar;
    const Actual365Fixed dc;
    using Curve = PiecewiseYieldCurve<Discount, LogLinear>;
    auto rate = ext::make_shared<SimpleQuote>(0.04);
    auto deposit = ext::make_shared<DepositRateHelper>(
        Handle<Quote>(rate), 1 * Years, 0, calendar, ModifiedFollowing, false, dc);
    auto forecast = ext::make_shared<Curve>(
        today, std::vector<ext::shared_ptr<RateHelper>>{deposit}, dc);
    auto shortIndex = ext::make_shared<Bkbm1M>(
        Handle<YieldTermStructure>(flatRate(today, 0.02, dc)));
    auto longIndex = ext::make_shared<Bkbm3M>(Handle<YieldTermStructure>(forecast));
    auto overnight = ext::make_shared<OvernightIndex>("Nzionia", 0, NZDCurrency(), calendar, dc);
    auto helper = ext::make_shared<OvernightIborBasisSwapRateHelper>(
        makeQuoteHandle(0.0012), 8 * Months, 2, calendar, ModifiedFollowing, false,
        overnight, longIndex, Handle<YieldTermStructure>(), true, 2, std::nullopt, true,
        DateGeneration::Backward, RateAveraging::Compound, false, false,
        StubIndexSelection{StubIndexSelection::Interpolated, {shortIndex, longIndex}});
    auto basis = ext::make_shared<Curve>(
        today, std::vector<ext::shared_ptr<RateHelper>>{helper}, dc);
    basis->discount(helper->pillarDate());
    const Leg& leg = helper->swap()->leg(1);
    auto stub = ext::dynamic_pointer_cast<StubIborCoupon>(leg.front());
    auto regular = ext::dynamic_pointer_cast<IborCoupon>(leg.back());
    BOOST_REQUIRE(stub && regular);
    BOOST_REQUIRE(stub->fixingDate() > today);
    BOOST_REQUIRE(regular->date() > regular->fixingMaturityDate());

    CurveJacobianGraph graph;
    graph.add(basis);
    graph.add(forecast);
    // Hold the basis nodes fixed while independently repricing at bumped deposit quotes.
    basis->freeze();
    auto checkRow = [&](bool expectAnalytic) {
        std::vector<bool> analytic;
        Matrix jacobian = graph.crossJacobian(*basis, *forecast, &analytic);
        BOOST_REQUIRE_EQUAL(analytic.size(), 1);
        BOOST_CHECK_EQUAL(analytic.front(), expectAnalytic);
        const Rate baseRate = rate->value();
        const Real bump = 1.0e-5;
        rate->setValue(baseRate + bump);
        Real up = helper->impliedQuote();
        DiscountFactor upNode = forecast->discount(deposit->pillarDate());
        rate->setValue(baseRate - bump);
        Real down = helper->impliedQuote();
        DiscountFactor downNode = forecast->discount(deposit->pillarDate());
        rate->setValue(baseRate);
        // Compare dQ/dP for the only free forecast node, allowing for bump truncation.
        QL_CHECK_CLOSE_FRACTION(jacobian[0][0], (up - down) / (upNode - downNode), 1.0e-7);
    };
    checkRow(true);

    Handle<OptionletVolatilityStructure> vol(
        ext::make_shared<ConstantOptionletVolatility>(today, calendar, Following, 0.30, dc));
    // Zero elapsed variance at the stub fixing keeps the bivariate stub priceable
    // without a single forwarding curve. The later regular fixing has a timing adjustment.
    Handle<OptionletVolatilityStructure> timingVol(ext::make_shared<ConstantOptionletVolatility>(
        stub->fixingDate(), calendar, Following, 0.30, dc));
    auto bivariate = ext::make_shared<BlackIborCouponPricer>(
        timingVol, BlackIborCouponPricer::BivariateLognormal);
    auto quanto = ext::make_shared<BlackIborQuantoCouponPricer>(
        Handle<BlackVolTermStructure>(flatVol(today, 0.20, dc)), makeQuoteHandle(0.5), vol);
    const auto plainRegular = regular->pricer();
    const auto plainStub = stub->pricer();
    auto checkAdjustedPricer = [&](const ext::shared_ptr<IborCouponPricer>& pricer) {
        regular->setPricer(pricer);
        BOOST_CHECK_GT(std::fabs(regular->adjustedFixing() - regular->indexFixing()), 1.0e-10);
        auto s = helper->impliedQuoteSensitivitiesByCurve();
        BOOST_REQUIRE(s.available);
        BOOST_CHECK_EQUAL(s.incomplete.count(forecast.get()), 1);
        checkRow(false);
        regular->setPricer(plainRegular);

        stub->setPricer(pricer);
        BOOST_CHECK(!helper->impliedQuoteSensitivitiesByCurve().available);
        checkRow(false);
        stub->setPricer(plainStub);
    };
    checkAdjustedPricer(bivariate);
    checkAdjustedPricer(quanto);
    basis->unfreeze();
}

BOOST_AUTO_TEST_CASE(testIborIborStubIndexBootstrap) {
    BOOST_TEST_MESSAGE(
        "Testing ibor-ibor bootstrap with an interpolated stub on the exogenous leg...");

    auto calendar = NewZealand();

    Handle<YieldTermStructure> shortForecastCurve(flatRate(0.02, Actual365Fixed()));
    Handle<YieldTermStructure> otherForecastCurve(flatRate(0.04, Actual365Fixed()));
    Handle<YieldTermStructure> discountCurve(flatRate(0.03, Actual365Fixed()));

    auto bkbm1m = ext::make_shared<Bkbm1M>(shortForecastCurve);
    auto bkbm3m = ext::make_shared<Bkbm3M>();  // curve to be bootstrapped
    auto bkbm6m = ext::make_shared<Bkbm6M>(otherForecastCurve);

    StubIndexSelection otherConfig{StubIndexSelection::Interpolated, {bkbm1m, bkbm6m}};

    auto makeHelper = [&](Spread basis, const Period& tenor) {
        return ext::make_shared<IborIborBasisSwapRateHelper>(
            makeQuoteHandle(basis), tenor, 0, calendar, ModifiedFollowing, false,
            bkbm3m, bkbm6m, discountCurve,
            true,  // bootstrap the base (3M) curve; the 6M leg is exogenous
            true, DateGeneration::Backward, 0, StubIndexSelection{}, otherConfig);
    };

    std::vector<ext::shared_ptr<RateHelper>> helpers = {
        makeHelper(10e-4, 6 * Months),
        makeHelper(12e-4, 8 * Months),
        makeHelper(15e-4, 1 * Years)};

    // the 8M helper's backward semiannual schedule has a broken front period
    // on the exogenous 6M leg
    auto stubHelper = ext::dynamic_pointer_cast<IborIborBasisSwapRateHelper>(helpers[1]);
    auto stubCoupon =
        ext::dynamic_pointer_cast<StubIborCoupon>(stubHelper->swap()->leg(1).front());
    BOOST_REQUIRE(stubCoupon);

    const Date fixingDate = stubCoupon->fixingDate();
    const Date valueDate = stubCoupon->accrualStartDate();
    const Date target = stubCoupon->accrualEndDate();
    const Date shortMaturity = bkbm1m->maturityDate(valueDate);
    const Date longMaturity = bkbm6m->maturityDate(valueDate);
    BOOST_REQUIRE(shortMaturity < target && target < longMaturity);
    const Real weight = Real(target - shortMaturity) / Real(longMaturity - shortMaturity);
    const Rate expected = bkbm1m->fixing(fixingDate) +
        (bkbm6m->fixing(fixingDate) - bkbm1m->fixing(fixingDate)) * weight;
    QL_CHECK_SMALL(stubCoupon->indexFixing() - expected, 1e-14);

    auto curve = ext::make_shared<PiecewiseYieldCurve<ZeroYield, Linear>>(
        0, calendar, helpers, Actual365Fixed());
    curve->discount(1.0);
    for (const auto& h : helpers)
        QL_CHECK_SMALL(h->impliedQuote() - h->quote()->value(), 1e-10);

    checkAnalyticQuoteSensitivities(helpers, curve, "ibor-ibor basis swap with stub");

    // the selection is rejected on the leg whose curve is being bootstrapped
    BOOST_CHECK_EXCEPTION(
        auto rejected = ext::make_shared<IborIborBasisSwapRateHelper>(
            makeQuoteHandle(10e-4), 8 * Months, 0, calendar, ModifiedFollowing, false,
            bkbm3m, bkbm6m, discountCurve, true, true, DateGeneration::Backward,
            0, otherConfig, StubIndexSelection{}),
        Error,
        ExpectedErrorMessage("stub index conventions are not supported on the leg whose forecast curve is being bootstrapped"));
}

BOOST_AUTO_TEST_CASE(testOvernightIborAveragingAndTelescopicValueDates) {
    BOOST_TEST_MESSAGE(
        "Testing averaging and telescopic value dates for overnight-IBOR helpers...");

    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    Handle<YieldTermStructure> curve(flatRate(0.01, Actual365Fixed()));
    auto overnightIndex = ext::make_shared<Sofr>(curve);
    auto iborIndex = ext::make_shared<USDLibor>(3 * Months, curve);
    Handle<Quote> basis(ext::make_shared<SimpleQuote>(0.0010));

    auto makeHelper = [&](RateAveraging::Type averagingMethod, bool telescopicValueDates) {
        return ext::make_shared<OvernightIborBasisSwapRateHelper>(
            basis, 2 * Years, 2, calendar, Following, false, overnightIndex,
            iborIndex, curve, false, 0, Annual, std::nullopt,
            DateGeneration::Backward, averagingMethod, telescopicValueDates);
    };

    auto fullSimpleHelper = makeHelper(RateAveraging::Simple, false);
    auto telescopicSimpleHelper = makeHelper(RateAveraging::Simple, true);
    auto fullCompoundedHelper = makeHelper(RateAveraging::Compound, false);
    auto telescopicCompoundedHelper = makeHelper(RateAveraging::Compound, true);

    auto overnightCoupon = [](const OvernightIborBasisSwapRateHelper& helper) {
        return ext::dynamic_pointer_cast<OvernightIndexedCoupon>(
            helper.swap()->leg(0).front());
    };
    auto fullSimpleCoupon = overnightCoupon(*fullSimpleHelper);
    auto telescopicSimpleCoupon = overnightCoupon(*telescopicSimpleHelper);
    auto fullCompoundedCoupon = overnightCoupon(*fullCompoundedHelper);
    auto telescopicCompoundedCoupon = overnightCoupon(*telescopicCompoundedHelper);
    BOOST_REQUIRE(fullSimpleCoupon);
    BOOST_REQUIRE(telescopicSimpleCoupon);
    BOOST_REQUIRE(fullCompoundedCoupon);
    BOOST_REQUIRE(telescopicCompoundedCoupon);

    BOOST_CHECK_EQUAL(fullSimpleCoupon->averagingMethod(), RateAveraging::Simple);
    BOOST_CHECK_EQUAL(fullCompoundedCoupon->averagingMethod(), RateAveraging::Compound);
    BOOST_CHECK_EQUAL(telescopicSimpleCoupon->valueDates().size(),
                      fullSimpleCoupon->valueDates().size());
    BOOST_CHECK_LT(telescopicCompoundedCoupon->valueDates().size(),
                   fullCompoundedCoupon->valueDates().size());

    auto lastBaseCoupon = ext::dynamic_pointer_cast<OvernightIndexedCoupon>(
        telescopicCompoundedHelper->swap()->leg(0).back());
    auto lastOtherCoupon = ext::dynamic_pointer_cast<IborCoupon>(
        telescopicCompoundedHelper->swap()->leg(1).back());
    BOOST_REQUIRE(lastBaseCoupon);
    BOOST_REQUIRE(lastOtherCoupon);
    Date lastBaseFixingEndDate = overnightIndex->maturityDate(
        overnightIndex->valueDate(lastBaseCoupon->fixingDate()));
    Date lastPaymentDate = std::max(
        telescopicCompoundedHelper->swap()->leg(0).back()->date(),
        telescopicCompoundedHelper->swap()->leg(1).back()->date());
    Date expectedLatestRelevantDate =
        std::max({telescopicCompoundedHelper->maturityDate(), lastPaymentDate,
                  lastBaseFixingEndDate, lastOtherCoupon->fixingEndDate()});
    BOOST_CHECK_EQUAL(telescopicCompoundedHelper->latestRelevantDate(),
                      expectedLatestRelevantDate);

    testOvernightIborBootstrap(true, false, 0, false, RateAveraging::Simple, true);
}

BOOST_AUTO_TEST_CASE(testOvernightOvernightOtherCurveBootstrap) {
    BOOST_TEST_MESSAGE("Testing overnight-overnight basis-swap rate helpers "
                       "(other curve bootstrap)...");

    testOvernightOvernightBootstrap(false, false);
    testOvernightOvernightBootstrap(true, false);
}

BOOST_AUTO_TEST_CASE(testOvernightOvernightBaseCurveBootstrap) {
    BOOST_TEST_MESSAGE("Testing overnight-overnight basis-swap rate helpers "
                       "(base curve bootstrap)...");

    testOvernightOvernightBootstrap(false, true);
    testOvernightOvernightBootstrap(true, true);
}

BOOST_AUTO_TEST_CASE(testOvernightOvernightBootstrapWithLateLinkedDiscountCurve) {
    BOOST_TEST_MESSAGE("Testing overnight-overnight basis-swap rate helpers with a "
                       "late-linked discount curve...");

    testOvernightOvernightBootstrap(true, false, true);
}

BOOST_AUTO_TEST_CASE(testOvernightOvernightAnalyticQuoteSensitivities) {
    BOOST_TEST_MESSAGE(
        "Testing analytical overnight-overnight basis-swap quote sensitivities...");

    testOvernightOvernightBootstrap(
        true, false, false, RateAveraging::Compound, RateAveraging::Compound);
}

BOOST_AUTO_TEST_CASE(testOvernightOvernightDateGenerationRule) {
    BOOST_TEST_MESSAGE(
        "Testing the date-generation rule of overnight-overnight basis-swap helpers...");

    Settings::instance().evaluationDate() = Date(27, January, 2010);
    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    Handle<YieldTermStructure> curve(flatRate(0.01, Actual365Fixed()));
    auto baseIndex = ext::make_shared<FedFunds>(curve);
    auto otherIndex = ext::make_shared<Sofr>(curve);
    Handle<Quote> basis(ext::make_shared<SimpleQuote>(0.0010));

    OvernightOvernightBasisSwapRateHelper backwardHelper(
        basis, 18 * Months, 2, calendar, Following, false, baseIndex, otherIndex,
        curve, false, 0, Annual, RateAveraging::Compound, RateAveraging::Compound,
        false, DateGeneration::Backward);
    OvernightOvernightBasisSwapRateHelper defaultHelper(
        basis, 18 * Months, 2, calendar, Following, false, baseIndex, otherIndex,
        curve);
    OvernightOvernightBasisSwapRateHelper forwardHelper(
        basis, 18 * Months, 2, calendar, Following, false, baseIndex, otherIndex,
        curve, false, 0, Annual, RateAveraging::Compound, RateAveraging::Compound,
        false, DateGeneration::Forward);

    auto firstAccrualEnd = [](const OvernightOvernightBasisSwapRateHelper& helper,
                              Size leg) {
        return ext::dynamic_pointer_cast<Coupon>(helper.swap()->leg(leg).front())
            ->accrualEndDate();
    };
    Date spot = calendar.advance(Settings::instance().evaluationDate(), 2, Days);
    for (Size i = 0; i < 2; ++i) {
        BOOST_CHECK_EQUAL(backwardHelper.swap()->leg(i).size(), 2);
        BOOST_CHECK_EQUAL(defaultHelper.swap()->leg(i).size(), 2);
        BOOST_CHECK_EQUAL(forwardHelper.swap()->leg(i).size(), 2);
        BOOST_CHECK_EQUAL(firstAccrualEnd(backwardHelper, i),
                          calendar.adjust(spot + 6 * Months, Following));
        BOOST_CHECK_EQUAL(firstAccrualEnd(defaultHelper, i),
                          firstAccrualEnd(backwardHelper, i));
        BOOST_CHECK_EQUAL(firstAccrualEnd(forwardHelper, i),
                          calendar.adjust(spot + 1 * Years, Following));
    }

    Date expectedMaturity = calendar.adjust(spot + 18 * Months, Following);
    BOOST_CHECK_EQUAL(backwardHelper.maturityDate(), expectedMaturity);
    BOOST_CHECK_EQUAL(defaultHelper.maturityDate(), expectedMaturity);
    BOOST_CHECK_EQUAL(forwardHelper.maturityDate(), expectedMaturity);
}

BOOST_AUTO_TEST_CASE(testOvernightOvernightNoFrequency) {
    BOOST_TEST_MESSAGE(
        "Testing zero-coupon overnight-overnight basis-swap helpers...");

    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    Handle<YieldTermStructure> curve(flatRate(0.01, Actual365Fixed()));
    auto baseIndex = ext::make_shared<FedFunds>(curve);
    auto otherIndex = ext::make_shared<Sofr>(curve);
    Handle<Quote> basis(ext::make_shared<SimpleQuote>(0.0010));

    OvernightOvernightBasisSwapRateHelper helper(
        basis, 5 * Years, 2, calendar, Following, false, baseIndex, otherIndex,
        curve, false, 0, NoFrequency);

    BOOST_CHECK_EQUAL(helper.swap()->leg(0).size(), 1);
    BOOST_CHECK_EQUAL(helper.swap()->leg(1).size(), 1);
    auto baseCoupon = ext::dynamic_pointer_cast<Coupon>(helper.swap()->leg(0).front());
    auto otherCoupon = ext::dynamic_pointer_cast<Coupon>(helper.swap()->leg(1).front());
    BOOST_REQUIRE(baseCoupon);
    BOOST_REQUIRE(otherCoupon);
    BOOST_CHECK_EQUAL(baseCoupon->accrualStartDate(), helper.earliestDate());
    BOOST_CHECK_EQUAL(otherCoupon->accrualStartDate(), helper.earliestDate());
    BOOST_CHECK_EQUAL(baseCoupon->accrualEndDate(), helper.maturityDate());
    BOOST_CHECK_EQUAL(otherCoupon->accrualEndDate(), helper.maturityDate());
}

BOOST_AUTO_TEST_CASE(testOvernightOvernightTelescopicValueDatesWithSimpleAveraging) {
    BOOST_TEST_MESSAGE("Testing telescopic value dates with simple overnight averaging...");

    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    Handle<YieldTermStructure> forecastCurve(flatRate(0.01, Actual365Fixed()));
    auto baseIndex = ext::make_shared<FedFunds>(forecastCurve);
    auto otherIndex = ext::make_shared<Sofr>();

    auto makeHelper = [&](bool telescopicValueDates) {
        return ext::make_shared<OvernightOvernightBasisSwapRateHelper>(
            Handle<Quote>(ext::make_shared<SimpleQuote>(0.0010)), 1 * Years, 2,
            calendar, Following, false, baseIndex, otherIndex,
            Handle<YieldTermStructure>(), false, 0, Annual, RateAveraging::Simple,
            RateAveraging::Compound, telescopicValueDates);
    };

    auto fullScheduleHelper = makeHelper(false);
    auto telescopicHelper = makeHelper(true);

    auto fullSimpleCoupon = ext::dynamic_pointer_cast<OvernightIndexedCoupon>(
        fullScheduleHelper->swap()->leg(0).front());
    auto telescopicSimpleCoupon = ext::dynamic_pointer_cast<OvernightIndexedCoupon>(
        telescopicHelper->swap()->leg(0).front());
    auto fullCompoundedCoupon = ext::dynamic_pointer_cast<OvernightIndexedCoupon>(
        fullScheduleHelper->swap()->leg(1).front());
    auto telescopicCompoundedCoupon = ext::dynamic_pointer_cast<OvernightIndexedCoupon>(
        telescopicHelper->swap()->leg(1).front());

    BOOST_REQUIRE(fullSimpleCoupon);
    BOOST_REQUIRE(telescopicSimpleCoupon);
    BOOST_REQUIRE(fullCompoundedCoupon);
    BOOST_REQUIRE(telescopicCompoundedCoupon);
    BOOST_CHECK_EQUAL(telescopicSimpleCoupon->valueDates().size(),
                      fullSimpleCoupon->valueDates().size());
    BOOST_CHECK_LT(telescopicCompoundedCoupon->valueDates().size(),
                   fullCompoundedCoupon->valueDates().size());
    QL_CHECK_SMALL(telescopicSimpleCoupon->rate() - fullSimpleCoupon->rate(), 1.0e-14);
}

BOOST_AUTO_TEST_CASE(testOvernightIborMarginOnIborLeg) {
    BOOST_TEST_MESSAGE(
        "Testing overnight-ibor basis-swap helper with the margin quoted on the ibor leg...");

    std::vector<BasisSwapQuote> quotes = {
        { 1, Years,  -0.0010 },
        { 2, Years,  -0.0012 },
        { 5, Years,  -0.0015 },
        { 10, Years, -0.0020 },
    };

    Natural settlementDays = 2;
    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    auto convention = Following;
    auto endOfMonth = false;

    Handle<YieldTermStructure> knownForecastCurve(flatRate(0.01, Actual365Fixed()));
    Handle<YieldTermStructure> discountCurve(flatRate(0.005, Actual365Fixed()));

    ext::shared_ptr<OvernightIndex> baseIndex = ext::make_shared<Sofr>(knownForecastCurve);
    ext::shared_ptr<IborIndex> otherIndex = ext::make_shared<USDLibor>(6 * Months);

    std::vector<ext::shared_ptr<RateHelper>> helpers;
    for (auto q : quotes) {
        auto h = ext::make_shared<OvernightIborBasisSwapRateHelper>(
                Handle<Quote>(ext::make_shared<SimpleQuote>(q.basis)),
                Period(q.n, q.units), settlementDays, calendar, convention, endOfMonth,
                baseIndex, otherIndex, discountCurve, false, 0,
                std::nullopt, std::nullopt, DateGeneration::Backward,
                RateAveraging::Compound, false, true);
        helpers.push_back(h);
    }

    auto bootstrappedCurve = ext::make_shared<PiecewiseYieldCurve<ZeroYield, Linear>>
        (0, calendar, helpers, Actual365Fixed());

    Date today = Settings::instance().evaluationDate();
    Date spot = calendar.advance(today, settlementDays, Days);

    otherIndex = ext::make_shared<USDLibor>(6 * Months,
                                            Handle<YieldTermStructure>(bootstrappedCurve));

    for (auto q : quotes) {
        // create swaps and check they're fair
        Date maturity = spot + Period(q.n, q.units);

        Schedule s =
            MakeSchedule()
            .from(spot).to(maturity)
            .withTenor(otherIndex->tenor())
            .withCalendar(calendar)
            .withConvention(convention)
            .withRule(DateGeneration::Backward);

        Leg leg1 = OvernightLeg(s, baseIndex)
            .withNotionals(100.0);
        Leg leg2 = IborLeg(s, otherIndex)
            .withSpreads(q.basis)
            .withNotionals(100.0);

        Swap swap(leg1, leg2);
        swap.setPricingEngine(ext::make_shared<DiscountingSwapEngine>(discountCurve));

        Real NPV = swap.NPV();
        Real tolerance = 1e-8;
        if (std::fabs(NPV) > tolerance) {
            BOOST_ERROR("Failed to price fair " << q.n << "-year(s) swap:"
                        << "\n    calculated: " << NPV);
        }
    }
}

BOOST_AUTO_TEST_CASE(testOvernightIborMarginOnIborLegJacobian) {
    BOOST_TEST_MESSAGE("Testing analytical Jacobian of the overnight-ibor basis-swap "
                       "helper with the margin quoted on the ibor leg...");

    // The margin leg selects the annuity impliedQuote() divides by and flips
    // the sign of the fair basis.  The analytical sensitivities must follow,
    // or a bootstrap driven by them stops at a wrong point.  Mismatched leg
    // frequencies keep the two annuities apart, so the sign alone cannot
    // mask a wrong annuity.
    Natural settlementDays = 2;
    auto calendar = UnitedStates(UnitedStates::GovernmentBond);
    Handle<YieldTermStructure> knownForecastCurve(flatRate(0.01, Actual365Fixed()));
    Handle<YieldTermStructure> discountCurve(flatRate(0.005, Actual365Fixed()));

    for (bool basisOnIborLeg : {false, true}) {
        auto baseIndex = ext::make_shared<Sofr>(knownForecastCurve);
        auto otherIndex = ext::make_shared<USDLibor>(6 * Months);
        std::vector<ext::shared_ptr<SimpleQuote>> quotes;
        std::vector<ext::shared_ptr<RateHelper>> helpers;
        for (const auto& [years, basis] : std::vector<std::pair<Integer, Spread>>{
                 {1, 0.0010}, {2, 0.0012}, {5, 0.0015}, {10, 0.0020}}) {
            auto q = ext::make_shared<SimpleQuote>(basisOnIborLeg ? -basis : basis);
            quotes.push_back(q);
            helpers.push_back(ext::make_shared<OvernightIborBasisSwapRateHelper>(
                Handle<Quote>(q), years * Years, settlementDays, calendar, Following,
                false, baseIndex, otherIndex, discountCurve, false, /*paymentLag=*/2,
                Annual, std::nullopt, DateGeneration::Backward,
                RateAveraging::Compound, false, basisOnIborLeg));
        }
        auto curve = ext::make_shared<PiecewiseYieldCurve<Discount, LogLinear>>(
            0, calendar, helpers, Actual365Fixed());
        curve->enableExtrapolation();

        curve->discount(helpers.back()->pillarDate());

        // the sign and annuity choice enter through the helper-level
        // sensitivities, which the tilt check validates against finite
        // differences; the single-curve rows themselves fall back to
        // finite differences because the helpers report exogenous
        // discount and forecast buckets the curve cannot prove
        // independent of itself
        checkAnalyticQuoteSensitivities(
            helpers, curve, basisOnIborLeg ? "margin-on-ibor-leg basis swap"
                                           : "margin-on-overnight-leg basis swap");

        Matrix J = curve->jacobian();
        BOOST_REQUIRE_EQUAL(J.rows(), quotes.size());
        BOOST_REQUIRE_EQUAL(J.columns(), curve->times().size() - 1);

        // bootstrap consistency requires J * dNodes/dQuotes = I
        Size rows = J.rows(), cols = J.columns();
        Matrix M(cols, rows);
        for (Size k = 0; k < rows; ++k) {
            Real q0 = quotes[k]->value(), h = 1.0e-6;
            quotes[k]->setValue(q0 + h);
            std::vector<Real> up = curve->data();
            quotes[k]->setValue(q0 - h);
            std::vector<Real> dn = curve->data();
            quotes[k]->setValue(q0);
            for (Size j = 0; j < cols; ++j)
                M[j][k] = (up[j + 1] - dn[j + 1]) / (2.0 * h);
        }
        Matrix P = J * M;
        for (Size i = 0; i < rows; ++i)
            for (Size k = 0; k < rows; ++k) {
                Real expected = (i == k) ? 1.0 : 0.0;
                if (std::fabs(P[i][k] - expected) > 1.0e-5)
                    BOOST_ERROR("product of Jacobian and node/quote sensitivities "
                                "is not the identity at (" << i << "," << k << "): "
                                << P[i][k] << " (expected " << expected
                                << ", basisOnIborLeg = " << basisOnIborLeg << ")");
            }
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
