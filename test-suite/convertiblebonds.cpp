/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2006, 2008, 2009 StatPro Italia srl
 Copyright (C) 2007 Ferdinando Ametrano
 Copyright (C) 2026 Mahimn Patel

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
#include <ql/instruments/bonds/convertiblebonds.hpp>
#include <ql/instruments/bonds/zerocouponbond.hpp>
#include <ql/instruments/bonds/fixedratebond.hpp>
#include <ql/instruments/bonds/floatingratebond.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <ql/pricingengines/bond/binomialconvertibleengine.hpp>
#include <ql/pricingengines/bond/discretizedconvertible.hpp>
#include <ql/pricingengines/vanilla/binomialengine.hpp>
#include <ql/time/calendars/target.hpp>
#include <ql/time/calendars/unitedstates.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/actual364.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <ql/time/daycounters/thirty360.hpp>
#include <ql/indexes/ibor/euribor.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/termstructures/yield/forwardcurve.hpp>
#include <ql/termstructures/yield/forwardspreadedtermstructure.hpp>
#include <ql/termstructures/volatility/equityfx/blackconstantvol.hpp>
#include <ql/termstructures/volatility/optionlet/constantoptionletvol.hpp>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/math/interpolations/backwardflatinterpolation.hpp>
#include <ql/utilities/dataformatters.hpp>
#include <ql/cashflows/couponpricer.hpp>
#include <ql/cashflows/cashflows.hpp>
#include <ql/cashflows/simplecashflow.hpp>
#include <ql/pricingengines/bond/discountingbondengine.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(ConvertibleBondTests)

struct CommonVars {
    // global data
    Date today, issueDate, maturityDate;
    Calendar calendar;
    DayCounter dayCounter;
    Frequency frequency;
    Natural settlementDays, fixingDays;

    RelinkableHandle<Quote> underlying;
    RelinkableHandle<YieldTermStructure> dividendYield, riskFreeRate;
    RelinkableHandle<BlackVolTermStructure> volatility;
    ext::shared_ptr<BlackScholesMertonProcess> process;

    RelinkableHandle<Quote> creditSpread;

    CallabilitySchedule no_callability;

    Real faceAmount, redemption, conversionRatio;

    // setup
    CommonVars() {
        calendar = TARGET();

        today = Settings::instance().evaluationDate();

        dayCounter = Actual360();
        frequency = Annual;
        settlementDays = 3;

        fixingDays = 2;
        issueDate = calendar.advance(today, fixingDays, Days);
        maturityDate = calendar.advance(issueDate, 10, Years);
        // reset to avoid inconsistencies as the schedule is backwards
        issueDate = calendar.advance(maturityDate, -10, Years);
        fixingDays = calendar.businessDaysBetween(today, issueDate);

        underlying.linkTo(ext::make_shared<SimpleQuote>(50.0));
        dividendYield.linkTo(flatRate(today, 0.02, dayCounter));
        riskFreeRate.linkTo(flatRate(today, 0.05, dayCounter));
        volatility.linkTo(flatVol(today, 0.15, dayCounter));

        process = ext::make_shared<BlackScholesMertonProcess>(
                    underlying, dividendYield, riskFreeRate, volatility);

        creditSpread.linkTo(ext::make_shared<SimpleQuote>(0.005));

        // it fails with 1000000
        // faceAmount = 1000000.0;
        faceAmount = 100.0;
        redemption = 100.0;
        conversionRatio = redemption/underlying->value();
    }
};


BOOST_AUTO_TEST_CASE(testBond) {

    /* when deeply out-of-the-money, the value of the convertible bond
       should equal that of the underlying plain-vanilla bond. */

    BOOST_TEST_MESSAGE(
       "Testing out-of-the-money convertible bonds against vanilla bonds...");

    CommonVars vars;

    vars.conversionRatio = 1.0e-16;

    ext::shared_ptr<Exercise> euExercise =
        ext::make_shared<EuropeanExercise>(vars.maturityDate);
    ext::shared_ptr<Exercise> amExercise =
        ext::make_shared<AmericanExercise>(vars.issueDate,
                                             vars.maturityDate);

    Size timeSteps = 1001;
    ext::shared_ptr<PricingEngine> engine =
        ext::make_shared<BinomialConvertibleEngine<CoxRossRubinstein> >(vars.process,
            timeSteps, 
            vars.creditSpread);

    Handle<YieldTermStructure> discountCurve(
         ext::make_shared<ForwardSpreadedTermStructure>(vars.riskFreeRate,
                                                        vars.creditSpread));

    // zero-coupon

    Schedule schedule =
        MakeSchedule().from(vars.issueDate)
                      .to(vars.maturityDate)
                      .withFrequency(Once)
                      .withCalendar(vars.calendar)
                      .backwards();

    ConvertibleZeroCouponBond euZero(euExercise, vars.conversionRatio,
                                     vars.no_callability,
                                     vars.issueDate, vars.settlementDays,
                                     vars.dayCounter, schedule,
                                     vars.redemption);
    euZero.setPricingEngine(engine);

    ConvertibleZeroCouponBond amZero(amExercise, vars.conversionRatio,
                                     vars.no_callability,
                                     vars.issueDate, vars.settlementDays,
                                     vars.dayCounter, schedule,
                                     vars.redemption);
    amZero.setPricingEngine(engine);

    ZeroCouponBond zero(vars.settlementDays, vars.calendar,
                        100.0, vars.maturityDate,
                        Following, vars.redemption, vars.issueDate);

    ext::shared_ptr<PricingEngine> bondEngine =
        ext::make_shared<DiscountingBondEngine>(discountCurve);
    zero.setPricingEngine(bondEngine);

    Real tolerance = 1.0e-2 * (vars.faceAmount/100.0);

    Real error = std::fabs(euZero.NPV()-zero.settlementValue());
    if (error > tolerance) {
        BOOST_ERROR("failed to reproduce zero-coupon bond price:"
                    << "\n    calculated: " << euZero.NPV()
                    << "\n    expected:   " << zero.settlementValue()
                    << "\n    error:      " << error);
    }

    error = std::fabs(amZero.NPV()-zero.settlementValue());
    if (error > tolerance) {
        BOOST_ERROR("failed to reproduce zero-coupon bond price:"
                    << "\n    calculated: " << amZero.NPV()
                    << "\n    expected:   " << zero.settlementValue()
                    << "\n    error:      " << error);
    }

    // coupon

    std::vector<Rate> coupons(1, 0.05);

    schedule = MakeSchedule().from(vars.issueDate)
                             .to(vars.maturityDate)
                             .withFrequency(vars.frequency)
                             .withCalendar(vars.calendar)
                             .backwards();

    ConvertibleFixedCouponBond euFixed(euExercise, vars.conversionRatio,
                                       vars.no_callability,
                                       vars.issueDate, vars.settlementDays,
                                       coupons, vars.dayCounter,
                                       schedule, vars.redemption);
    euFixed.setPricingEngine(engine);

    ConvertibleFixedCouponBond amFixed(amExercise, vars.conversionRatio,
                                       vars.no_callability,
                                       vars.issueDate, vars.settlementDays,
                                       coupons, vars.dayCounter,
                                       schedule, vars.redemption);
    amFixed.setPricingEngine(engine);

    FixedRateBond fixed(vars.settlementDays, vars.faceAmount, schedule,
                        coupons, vars.dayCounter, Following,
                        vars.redemption, vars.issueDate);

    fixed.setPricingEngine(bondEngine);

    tolerance = 2.0e-2 * (vars.faceAmount/100.0);

    error = std::fabs(euFixed.NPV()-fixed.settlementValue());
    if (error > tolerance) {
        BOOST_ERROR("failed to reproduce fixed-coupon bond price:"
                    << "\n    calculated: " << euFixed.NPV()
                    << "\n    expected:   " << fixed.settlementValue()
                    << "\n    error:      " << error);
    }

    error = std::fabs(amFixed.NPV()-fixed.settlementValue());
    if (error > tolerance) {
        BOOST_ERROR("failed to reproduce fixed-coupon bond price:"
                    << "\n    calculated: " << amFixed.NPV()
                    << "\n    expected:   " << fixed.settlementValue()
                    << "\n    error:      " << error);
    }

    // floating-rate

    ext::shared_ptr<IborIndex> index =
        ext::make_shared<Euribor1Y>(discountCurve);
    std::vector<Real> gearings(1, 1.0);
    std::vector<Rate> spreads;

    ConvertibleFloatingRateBond euFloating(euExercise, vars.conversionRatio,
                                           vars.no_callability,
                                           vars.issueDate, vars.settlementDays,
                                           index, vars.fixingDays, spreads,
                                           vars.dayCounter, schedule,
                                           vars.redemption);
    euFloating.setPricingEngine(engine);

    ConvertibleFloatingRateBond amFloating(amExercise, vars.conversionRatio,
                                           vars.no_callability,
                                           vars.issueDate, vars.settlementDays,
                                           index, vars.fixingDays, spreads,
                                           vars.dayCounter, schedule,
                                           vars.redemption);
    amFloating.setPricingEngine(engine);

    ext::shared_ptr<IborCouponPricer> pricer =
        ext::make_shared<BlackIborCouponPricer>(
            Handle<OptionletVolatilityStructure>());

    Schedule floatSchedule(vars.issueDate, vars.maturityDate,
                           Period(vars.frequency),
                           vars.calendar, Following, Following,
                           DateGeneration::Backward, false);

    FloatingRateBond floating(vars.settlementDays, vars.faceAmount, floatSchedule,
                              index, vars.dayCounter, Following, vars.fixingDays,
                              gearings, spreads,
                              std::vector<Rate>(), std::vector<Rate>(),
                              false,
                              vars.redemption, vars.issueDate);

    floating.setPricingEngine(bondEngine);
    setCouponPricer(floating.cashflows(),pricer);

    tolerance = 2.0e-2 * (vars.faceAmount/100.0);

    error = std::fabs(euFloating.NPV()-floating.settlementValue());
    if (error > tolerance) {
        BOOST_ERROR("failed to reproduce floating-rate bond price:"
                    << "\n    calculated: " << euFloating.NPV()
                    << "\n    expected:   " << floating.settlementValue()
                    << "\n    error:      " << error);
    }

    error = std::fabs(amFloating.NPV()-floating.settlementValue());
    if (error > tolerance) {
        BOOST_ERROR("failed to reproduce floating-rate bond price:"
                    << "\n    calculated: " << amFloating.NPV()
                    << "\n    expected:   " << floating.settlementValue()
                    << "\n    error:      " << error);
    }
}

BOOST_AUTO_TEST_CASE(testBinomialConversionAtMaturity) {

    BOOST_TEST_MESSAGE("Testing binomial convertible-bond conversion at maturity...");

    Date today(21, September, 2026);
    Settings::instance().evaluationDate() = today;
    DayCounter dc = Actual365Fixed();
    Date maturity = today + 91;
    auto spot = ext::make_shared<SimpleQuote>(100.0);
    Rate r = 0.05;
    Volatility sigma = 0.15;
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spot), Handle<YieldTermStructure>(flatRate(today, 0.0, dc)),
        Handle<YieldTermStructure>(flatRate(today, r, dc)),
        Handle<BlackVolTermStructure>(flatVol(today, sigma, dc)));
    Handle<Quote> creditSpread(ext::make_shared<SimpleQuote>(0.0));
    Size timeSteps = 51;
    auto engine = ext::make_shared<BinomialConvertibleEngine<CoxRossRubinstein>>(
        process, timeSteps, creditSpread);
    auto europeanExercise = ext::make_shared<EuropeanExercise>(maturity);
    auto americanExercise = ext::make_shared<AmericanExercise>(maturity, maturity);
    Schedule schedule = MakeSchedule().from(today).to(maturity).withFrequency(Once)
                                      .withCalendar(NullCalendar()).withConvention(Unadjusted);
    Real conversionRatio = 2.0;
    Real redemption = 100.0;
    CallabilitySchedule noCallability;
    ConvertibleZeroCouponBond european(europeanExercise, conversionRatio, noCallability,
                                       today, 0, dc, schedule, redemption);
    ConvertibleZeroCouponBond american(americanExercise, conversionRatio, noCallability,
                                       today, 0, dc, schedule, redemption);
    european.setPricingEngine(engine);
    american.setPricingEngine(engine);
    Real europeanValue = european.NPV();
    Real americanValue = american.NPV();

    // Even the lowest terminal CRR stock node converts for more than redemption.
    // Discounting that minimum payoff at the risk-free rate gives a lower bound.
    Time dt = dc.yearFraction(today, maturity) / timeSteps;
    Real minimumConversion = conversionRatio * spot->value()
                           * std::exp(-(timeSteps * sigma * std::sqrt(dt)));
    Real lowerBound = minimumConversion * std::exp(-r * dt * timeSteps);
    BOOST_REQUIRE_GT(minimumConversion, redemption);
    BOOST_CHECK_MESSAGE(americanValue >= lowerBound - 1.0e-10,
                        "Terminal-only American convertible value " << americanValue
                        << " is below discounted minimum conversion value " << lowerBound);
    BOOST_CHECK_MESSAGE(std::fabs(americanValue - europeanValue) <= 1.0e-10,
                        "Terminal-only American convertible value " << americanValue
                        << " differs from European value " << europeanValue);
}

BOOST_AUTO_TEST_CASE(testOption) {

    /* a zero-coupon convertible bond with no credit spread is
       equivalent to a call option. */

    BOOST_TEST_MESSAGE(
       "Testing zero-coupon convertible bonds against vanilla option...");

    CommonVars vars;

    ext::shared_ptr<Exercise> euExercise =
        ext::make_shared<EuropeanExercise>(vars.maturityDate);

    vars.settlementDays = 0;

    Size timeSteps = 2001;
    ext::shared_ptr<PricingEngine> engine =
        ext::make_shared<BinomialConvertibleEngine<CoxRossRubinstein> >(
            vars.process, timeSteps, vars.creditSpread);
    ext::shared_ptr<PricingEngine> vanillaEngine =
        ext::make_shared<BinomialVanillaEngine<CoxRossRubinstein> >(
            vars.process, timeSteps);

    vars.creditSpread.linkTo(ext::make_shared<SimpleQuote>(0.0));

    Real conversionStrike = vars.redemption/vars.conversionRatio;
    ext::shared_ptr<StrikedTypePayoff> payoff =
        ext::make_shared<PlainVanillaPayoff>(Option::Call, conversionStrike);

    Schedule schedule = MakeSchedule().from(vars.issueDate)
                                      .to(vars.maturityDate)
                                      .withFrequency(Once)
                                      .withCalendar(vars.calendar)
                                      .backwards();

    ConvertibleZeroCouponBond euZero(euExercise, vars.conversionRatio,
                                     vars.no_callability,
                                     vars.issueDate, vars.settlementDays,
                                     vars.dayCounter, schedule,
                                     vars.redemption);
    euZero.setPricingEngine(engine);

    VanillaOption euOption(payoff, euExercise);
    euOption.setPricingEngine(vanillaEngine);

    Real tolerance = 5.0e-2 * (vars.faceAmount/100.0);

    Real expected = vars.faceAmount/100.0 *
        (vars.redemption * vars.riskFreeRate->discount(vars.maturityDate)
         + vars.conversionRatio* euOption.NPV());
    Real error = std::fabs(euZero.NPV()-expected);
    if (error > tolerance) {
        BOOST_ERROR("failed to reproduce plain-option price:"
                    << "\n    calculated: " << euZero.NPV()
                    << "\n    expected:   " << expected
                    << "\n    error:      " << error
                    << "\n    tolerance:      " << tolerance);
    }
}

/* helpers for the tests of the credit-risk treatment */

struct CreditVars {
    Date today;
    DayCounter dayCounter;
    Handle<Quote> creditSpread;
    ext::shared_ptr<BlackScholesMertonProcess> process;

    CreditVars(DayCounter dc, Real spot, Rate r, Rate q, Volatility v, Spread s)
    : today(1, January, 2021), dayCounter(std::move(dc)),
      creditSpread(ext::make_shared<SimpleQuote>(s)) {
        Settings::instance().evaluationDate() = today;
        process = ext::make_shared<BlackScholesMertonProcess>(
            Handle<Quote>(ext::make_shared<SimpleQuote>(spot)),
            Handle<YieldTermStructure>(flatRate(today, q, dayCounter)),
            Handle<YieldTermStructure>(flatRate(today, r, dayCounter)),
            Handle<BlackVolTermStructure>(flatVol(today, v, dayCounter)));
    }
};

// Cox-Ross-Rubinstein tree with the textbook probabilities; those in the
// CoxRossRubinstein class are only equal to the first order in dt.
class TextbookCoxRossRubinstein : public EqualJumpsBinomialTree<TextbookCoxRossRubinstein> {
  public:
    TextbookCoxRossRubinstein(const ext::shared_ptr<StochasticProcess1D>& process,
                              Time end,
                              Size steps,
                              Real)
    : EqualJumpsBinomialTree<TextbookCoxRossRubinstein>(process, end, steps) {
        dx_ = process->stdDeviation(0.0, x0_, dt_);
        Real up = std::exp(dx_), down = std::exp(-dx_);
        pu_ = (std::exp(driftPerStep_ + 0.5*dx_*dx_) - down) / (up - down);
        pd_ = 1.0 - pu_;
    }
};

BOOST_AUTO_TEST_CASE(testPublishedBinomialTree) {
    BOOST_TEST_MESSAGE("Testing callable convertible bond against published "
                       "Tsiveriotis-Fernandes tree...");

    // Three-step tree with a call at 115 and conversion at any time.
    // The price is from the documentation of the cbondbycrr function in
    // MATLAB's Financial Instruments Toolbox, which uses the same model.
    CreditVars vars(Actual364(), 50.0, 0.10, 0.0, 0.30, 0.05);
    Date maturity = vars.today + 272;
    Size timeSteps = 3;

    CallabilitySchedule callability;
    for (Integer days : { 91, 181, 272 })
        callability.push_back(ext::make_shared<Callability>(
            Bond::Price(115.0, Bond::Price::Dirty), Callability::Call, vars.today + days));

    Schedule schedule = MakeSchedule().from(vars.today).to(maturity).withFrequency(Once);
    ConvertibleZeroCouponBond bond(ext::make_shared<AmericanExercise>(vars.today, maturity),
                                   2.0, callability, vars.today, 0, vars.dayCounter, schedule);
    bond.setPricingEngine(ext::make_shared<BinomialConvertibleEngine<TextbookCoxRossRubinstein>>(
        vars.process, timeSteps, vars.creditSpread));

    Real expected = 104.9490;
    Real tolerance = 1.0e-4;
    if (std::fabs(bond.NPV() - expected) > tolerance)
        BOOST_ERROR("failed to reproduce published price:"
                    << std::fixed << std::setprecision(4)
                    << "\n    calculated: " << bond.NPV()
                    << "\n    expected:   " << expected);
}

BOOST_AUTO_TEST_CASE(testPublishedCallableAndPuttableBond) {
    BOOST_TEST_MESSAGE("Testing callable and puttable convertible bond against "
                       "published finite-difference results...");

    // E. Ayache, P. A. Forsyth and K. R. Vetzal, "The Valuation of
    // Convertible Bonds With Credit Risk", 2003.  The bond in table 1 can
    // be converted at any time, called at 110 (clean) in the last three
    // years and put at 105 (clean) after three years.  The expected values
    // are those on the finest grids in tables 3 and 4.
    struct Case { Spread creditSpread; Real expected; Real tolerance; };
    Case cases[] = { { 0.00, 125.9529, 0.02 },
                     { 0.02, 123.9705, 0.05 } };

    for (const auto& c : cases) {
        CreditVars vars(Thirty360(Thirty360::BondBasis), 100.0, 0.05, 0.0, 0.20, c.creditSpread);
        Date maturity(1, January, 2026);
        Date firstCall(1, January, 2023), putDate(1, January, 2024);
        // the tree has a step every other day, and the bond can be called at each
        Size timeSteps = 900;

        CallabilitySchedule callability;
        for (Date d = firstCall; d < maturity; ++d) {
            if (d.dayOfMonth() % 2 == 1 && d.dayOfMonth() != 31)
                callability.push_back(ext::make_shared<Callability>(
                    Bond::Price(110.0, Bond::Price::Clean), Callability::Call, d));
        }
        callability.push_back(ext::make_shared<Callability>(
            Bond::Price(105.0, Bond::Price::Clean), Callability::Put, putDate));

        Schedule schedule =
            MakeSchedule().from(vars.today).to(maturity).withFrequency(Semiannual);
        ConvertibleFixedCouponBond bond(ext::make_shared<AmericanExercise>(vars.today, maturity),
                                        1.0, callability, vars.today, 0, { 0.08 },
                                        vars.dayCounter, schedule);
        bond.setPricingEngine(ext::make_shared<BinomialConvertibleEngine<CoxRossRubinstein>>(
            vars.process, timeSteps, vars.creditSpread));

        if (std::fabs(bond.NPV() - c.expected) > c.tolerance)
            BOOST_ERROR("failed to reproduce published price:"
                        << std::fixed << std::setprecision(4)
                        << "\n    credit spread: " << c.creditSpread
                        << "\n    calculated:    " << bond.NPV()
                        << "\n    expected:      " << c.expected
                        << "\n    tolerance:     " << c.tolerance);
    }
}

BOOST_AUTO_TEST_CASE(testConversionAtMaturityAgainstClosedForm) {
    BOOST_TEST_MESSAGE("Testing risky convertible bonds against closed formula...");

    // When the bond can only be converted at maturity, its value is that of
    // a stock-or-nothing call discounted at the risk-free rate plus those of
    // a cash-or-nothing put and of the coupons discounted at the risky rate.
    Rate r = 0.04, q = 0.01;
    Volatility v = 0.30;
    Real ratio = 2.0;
    Real redemption = 100.0;
    Natural years = 5;
    Real dividend = 1.0;
    Size timeSteps = 2001;
    CumulativeNormalDistribution N;

    for (Real spot : { 35.0, 50.0, 65.0 }) {
        for (Spread s : { 0.0, 0.02, 0.05 }) {
            for (Rate coupon : { 0.0, 0.03 }) {
                for (bool withDividend : { false, true }) {
                    CreditVars vars(Thirty360(Thirty360::BondBasis), spot, r, q, v, s);
                    Date maturity = vars.today + years * Years;
                    Schedule schedule =
                        MakeSchedule().from(vars.today).to(maturity).withFrequency(Annual);
                    DividendSchedule dividends;
                    Real adjustedSpot = spot;
                    if (withDividend) {
                        dividends.push_back(ext::make_shared<FixedDividend>(
                            dividend, vars.today + 2 * Years));
                        adjustedSpot -= dividend * std::exp(-r * 2.0);
                    }

                    // no coupon at maturity, so that the holder compares
                    // the shares with the redemption only
                    std::vector<Rate> coupons(years, coupon);
                    coupons.back() = 0.0;
                    ConvertibleFixedCouponBond bond(
                        ext::make_shared<EuropeanExercise>(maturity), ratio,
                        CallabilitySchedule(), vars.today, 0, coupons, vars.dayCounter,
                        schedule, redemption);
                    bond.setPricingEngine(
                        ext::make_shared<BinomialConvertibleEngine<LeisenReimer>>(
                            vars.process, timeSteps, vars.creditSpread, dividends));

                    Time T = years;
                    Real stdDev = v * std::sqrt(T);
                    Real d1 = (std::log(ratio * adjustedSpot / redemption) + (r - q) * T) / stdDev +
                              0.5 * stdDev;
                    Real d2 = d1 - stdDev;
                    Real expected = ratio * adjustedSpot * std::exp(-q * T) * N(d1) +
                                    redemption * std::exp(-(r + s) * T) * N(-d2);
                    for (Natural i = 1; i < years; ++i)
                        expected += redemption * coupon * std::exp(-(r + s) * i);

                    Real tolerance = 2.0e-3;
                    if (std::fabs(bond.NPV() - expected) > tolerance)
                        BOOST_ERROR("failed to reproduce closed formula:"
                                    << "\n    spot:          " << spot
                                    << "\n    credit spread: " << s
                                    << "\n    coupon:        " << coupon
                                    << "\n    dividend:      " << withDividend
                                    << "\n    calculated:    " << bond.NPV()
                                    << "\n    expected:      " << expected
                                    << "\n    tolerance:     " << tolerance);
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testPutBearsCreditRisk) {
    BOOST_TEST_MESSAGE("Testing that puts of convertible bonds bear credit risk...");

    // The put price is so high that the holder always puts the bond, which
    // is therefore worth a cash payment by the issuer on the put date.
    Rate r = 0.04;
    Spread s = 0.05;
    CreditVars vars(Thirty360(Thirty360::BondBasis), 50.0, r, 0.0, 0.30, s);
    Date maturity = vars.today + 5 * Years, putDate = vars.today + 2 * Years;
    Real putPrice = 1.0e+4;

    CallabilitySchedule callability = { ext::make_shared<Callability>(
        Bond::Price(putPrice, Bond::Price::Dirty), Callability::Put, putDate) };
    Schedule schedule = MakeSchedule().from(vars.today).to(maturity).withFrequency(Once);
    ConvertibleZeroCouponBond bond(ext::make_shared<EuropeanExercise>(maturity), 2.0,
                                   callability, vars.today, 0, vars.dayCounter, schedule);
    bond.setPricingEngine(ext::make_shared<BinomialConvertibleEngine<CoxRossRubinstein>>(
        vars.process, 500, vars.creditSpread));

    Real expected = putPrice * std::exp(-(r + s) * 2.0);
    if (std::fabs(bond.NPV() - expected) > 1.0e-8 * putPrice)
        BOOST_ERROR("failed to reproduce value of certain put:"
                    << "\n    calculated: " << bond.NPV()
                    << "\n    expected:   " << expected);

    bond.setPricingEngine(ext::make_shared<BinomialConvertibleEngine<CoxRossRubinstein>>(
        vars.process, 500, vars.creditSpread, DividendSchedule(), true));
    QL_CHECK_SMALL(bond.NPV() - expected, 1.0e-8 * putPrice);
}

BOOST_AUTO_TEST_CASE(testCallPriceCreditRiskTreatment) {
    BOOST_TEST_MESSAGE("Testing the credit risk of issuer call payments...");

    // Two-year, two-step trees with all terminal stock payoffs below the
    // redemption.  This makes the continuation value at either intermediate
    // node a single risky discount of the redemption.  The call either
    // replaces it with cash, with shares, or leaves it unchanged.
    const Rate r = 0.04;
    const Volatility v = 0.20;
    const Real redemption = 150.0, ratio = 2.0;
    const Real up = std::exp(v), down = std::exp(-v);
    const Real pu = (std::exp(r) - down) / (up - down), pd = 1.0 - pu;
    const DiscountFactor riskFreeDiscount = std::exp(-r);
    for (Spread spread : { 0.0, 0.05 }) {
        const DiscountFactor riskyDiscount = std::exp(-(r + spread));
        const Real continuation = redemption * riskyDiscount;
        // Hard callable with and without conversion, a soft call triggered
        // outside the exercise period, a soft call triggered only at the up
        // node, and a nonbinding call.
        struct Case {
            Real spot;
            Real callPrice;
            bool convertible;
            Real trigger;
            Real expectedTF;
            Real expectedCash;
        };
        std::vector<Case> cases = {
            { 50.0, 100.0, false, Null<Real>(),
              100.0 * riskFreeDiscount,
              100.0 * riskyDiscount },
            { 50.0, 100.0, true, Null<Real>(),
              (pd * 100.0 + pu * ratio * 50.0 * up) * riskFreeDiscount,
              pd * 100.0 * riskyDiscount + pu * ratio * 50.0 * up * riskFreeDiscount },
            { 50.0, 100.0, false, 0.4,
              (pd * 100.0 + pu * ratio * 50.0 * up) * riskFreeDiscount,
              pd * 100.0 * riskyDiscount + pu * ratio * 50.0 * up * riskFreeDiscount },
            { 30.0, 100.0, true, 0.4,
              pd * continuation * riskyDiscount + pu * 100.0 * riskFreeDiscount,
              (pd * continuation + pu * 100.0) * riskyDiscount },
            { 50.0, 200.0, true, Null<Real>(),
              continuation * riskyDiscount,
              continuation * riskyDiscount }
        };
        for (const auto& c : cases) {
            BOOST_TEST_CONTEXT("spread=" << spread << ", spot=" << c.spot
                               << ", call price=" << c.callPrice
                               << ", convertible=" << c.convertible << ", trigger=" << c.trigger) {
                CreditVars vars(Thirty360(Thirty360::BondBasis), c.spot, r, 0.0, v, spread);
                Date maturity = vars.today + 2 * Years, callDate = vars.today + 1 * Years;
                Schedule schedule = MakeSchedule().from(vars.today).to(maturity).withFrequency(Once);
                CallabilitySchedule callability;
                if (c.trigger == Null<Real>())
                    callability.push_back(ext::make_shared<Callability>(
                        Bond::Price(c.callPrice, Bond::Price::Dirty), Callability::Call, callDate));
                else
                    callability.push_back(ext::make_shared<SoftCallability>(
                        Bond::Price(c.callPrice, Bond::Price::Dirty), callDate, c.trigger));

                ext::shared_ptr<Exercise> exercise;
                if (c.convertible)
                    exercise = ext::make_shared<AmericanExercise>(callDate, maturity);
                else
                    exercise = ext::make_shared<EuropeanExercise>(maturity);
                ConvertibleZeroCouponBond bond(exercise, ratio, callability, vars.today, 0,
                                               vars.dayCounter, schedule, redemption);
                using Engine = BinomialConvertibleEngine<TextbookCoxRossRubinstein>;
                // Existing constructor calls must keep the TF convention.
                bond.setPricingEngine(ext::make_shared<Engine>(vars.process, 2, vars.creditSpread));
                QL_CHECK_SMALL(bond.NPV() - c.expectedTF, 1.0e-10);
                const Real defaultPrice = bond.NPV();
                bond.setPricingEngine(ext::make_shared<Engine>(
                    vars.process, 2, vars.creditSpread, DividendSchedule(), false));
                QL_CHECK_SMALL(bond.NPV() - defaultPrice, 1.0e-12);
                bond.setPricingEngine(ext::make_shared<Engine>(
                    vars.process, 2, vars.creditSpread, DividendSchedule(), true));
                QL_CHECK_SMALL(bond.NPV() - c.expectedCash, 1.0e-10);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testCouponOnCallDateCreditRiskTreatment) {
    BOOST_TEST_MESSAGE("Testing coupon on the date of an issuer call...");

    const Rate r = 0.04;
    const Spread spread = 0.05;
    CreditVars vars(Thirty360(Thirty360::BondBasis), 20.0, r, 0.0, 0.20, spread);
    Date maturity = vars.today + 2 * Years, callDate = vars.today + 1 * Years;
    const Real callPrice = 100.0, redemption = 150.0;
    const Rate coupon = 0.02;
    const Real couponAmount = 100.0 * coupon;
    CallabilitySchedule callability = { ext::make_shared<Callability>(
        Bond::Price(callPrice, Bond::Price::Dirty), Callability::Call, callDate) };
    Schedule schedule = MakeSchedule().from(vars.today).to(maturity).withFrequency(Annual);
    ConvertibleFixedCouponBond bond(ext::make_shared<EuropeanExercise>(maturity), 2.0,
                                    callability, vars.today, 0, { coupon }, vars.dayCounter,
                                    schedule, redemption);
    using Engine = BinomialConvertibleEngine<TextbookCoxRossRubinstein>;
    // The coupon remains subject to credit risk under either convention.
    bond.setPricingEngine(ext::make_shared<Engine>(vars.process, 2, vars.creditSpread));
    Real expectedTF = callPrice * std::exp(-r) + couponAmount * std::exp(-(r + spread));
    QL_CHECK_SMALL(bond.NPV() - expectedTF, 1.0e-10);
    bond.setPricingEngine(ext::make_shared<Engine>(
        vars.process, 2, vars.creditSpread, DividendSchedule(), true));
    Real expectedCash = (callPrice + couponAmount) * std::exp(-(r + spread));
    QL_CHECK_SMALL(bond.NPV() - expectedCash, 1.0e-10);
}

BOOST_AUTO_TEST_CASE(testDividendsSpanningSettlementDate) {
    BOOST_TEST_MESSAGE(
        "Testing convertible bond dividend values spanning the settlement date...");

    Settings::instance().evaluationDate() = Date(15, January, 2024);
    CommonVars vars;

    ConvertibleBond::arguments args;
    args.exercise = ext::make_shared<EuropeanExercise>(vars.maturityDate);
    args.conversionRatio = vars.conversionRatio;
    args.cashflows.push_back(
        ext::make_shared<SimpleCashFlow>(vars.redemption, vars.maturityDate));
    args.issueDate = vars.issueDate;
    args.settlementDate =
        vars.calendar.advance(vars.today, vars.settlementDays, Days);
    args.settlementDays = vars.settlementDays;
    args.redemption = vars.redemption;

    const Date beforeSettlement = vars.calendar.advance(vars.today, 1, Days);
    const Date afterSettlement = vars.calendar.advance(args.settlementDate, 1, Years);
    const Real futureAmount = 10.0;
    const DividendSchedule dividends = {
        ext::make_shared<FixedDividend>(1.0, beforeSettlement),
        ext::make_shared<FixedDividend>(futureAmount, afterSettlement)};

    DiscretizedConvertible convertible(args, vars.process, dividends,
                                       vars.creditSpread);

    const Real expected =
        futureAmount * vars.riskFreeRate->discount(afterSettlement);
    BOOST_CHECK_EQUAL(convertible.dividendValues().size(), 1);
    QL_CHECK_CLOSE(convertible.dividendValues()[0], expected, 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testDividendBetweenEvaluationAndSettlement) {
    BOOST_TEST_MESSAGE(
        "Testing that a dividend between evaluation and settlement date "
        "is dropped from the convertible bond price...");

    // Evaluation date with a non-zero settlement lag so that a dividend
    // can fall strictly between the evaluation date and the settlement date.
    Date today = Date(15, January, 2024);
    Settings::instance().evaluationDate() = today;

    Calendar calendar = TARGET();
    DayCounter dayCounter = Actual360();
    Natural settlementDays = 3;
    Date settlementDate = calendar.advance(today, settlementDays, Days);

    // A dividend strictly between the evaluation date and settlement date.
    Date exDivDate = calendar.advance(today, 1, Days);
    QL_REQUIRE(exDivDate > today && exDivDate < settlementDate,
               "test setup: ex-div date must fall in the settlement lag");
    Real dividendAmount = 2.0;

    // Build a simple zero-coupon convertible bond.
    Date maturityDate = calendar.advance(today, 2, Years);
    Real redemption = 100.0;
    Real spot = 50.0;
    Real conversionRatio = 2.0;

    Handle<Quote> underlying(ext::make_shared<SimpleQuote>(spot));
    Handle<YieldTermStructure> dividendYield(
        ext::make_shared<FlatForward>(today, 0.0, dayCounter));
    Handle<YieldTermStructure> riskFreeRate(
        ext::make_shared<FlatForward>(today, 0.05, dayCounter));
    Handle<BlackVolTermStructure> volatility(
        ext::make_shared<BlackConstantVol>(today, calendar, 0.20, dayCounter));
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        underlying, dividendYield, riskFreeRate, volatility);

    Handle<Quote> creditSpread(ext::make_shared<SimpleQuote>(0.0));

    Schedule schedule(maturityDate - 1*Years, maturityDate,
                      Period(Annual), calendar,
                      Unadjusted, Unadjusted,
                      DateGeneration::Backward, false);

    auto exercise = ext::make_shared<EuropeanExercise>(maturityDate);
    ConvertibleZeroCouponBond bond(exercise, conversionRatio,
                                    CallabilitySchedule(),
                                    today, settlementDays,
                                    dayCounter, schedule,
                                    redemption);

    DividendSchedule dividendsWith = {
        ext::make_shared<FixedDividend>(dividendAmount, exDivDate)};
    DividendSchedule dividendsEmpty;

    auto engineWith = ext::make_shared<BinomialConvertibleEngine<CoxRossRubinstein> >(
        process, 500, creditSpread, dividendsWith);
    auto engineWithout = ext::make_shared<BinomialConvertibleEngine<CoxRossRubinstein> >(
        process, 500, creditSpread, dividendsEmpty);

    bond.setPricingEngine(engineWith);
    Real priceWithDividend = bond.NPV();

    bond.setPricingEngine(engineWithout);
    Real priceWithoutDividend = bond.NPV();

    // The in-lag dividend must reduce the price: it is subtracted
    // from s0 but never added back inside the tree (which is
    // anchored at the settlementDate).
    if (priceWithDividend >= priceWithoutDividend) {
        BOOST_ERROR("in-lag dividend did not reduce the convertible bond price:"
                    << "\n    with dividend:    " << priceWithDividend
                    << "\n    without dividend: " << priceWithoutDividend
                    << "\n    expected: with < without (dividend value must not vanish)");
    }

    // The price drop should be economically meaningful: roughly the dividend
    // amount rolled forward to the settlement date (zero rates here, so
    // approximately the dividend amount itself).  We use a wide tolerance
    // because the convertible's optionality dampens the spot sensitivity.
    Real expectedDrop = dividendAmount * conversionRatio;
    Real actualDrop = priceWithoutDividend - priceWithDividend;
    if (actualDrop < 0.5 * expectedDrop) {
        BOOST_ERROR("in-lag dividend price drop is too small:"
                    << "\n    actual drop:   " << actualDrop
                    << "\n    expected (~):  " << expectedDrop);
    }
}

BOOST_AUTO_TEST_CASE(testRegression) {

    BOOST_TEST_MESSAGE(
       "Testing fixed-coupon convertible bond in known regression case...");

    Date today = Date(23, December, 2008);
    Date tomorrow = today + 1;

    Settings::instance().evaluationDate() = tomorrow;

    Handle<Quote> u(ext::make_shared<SimpleQuote>(2.9084382818797443));

    std::vector<Date> dates(25);
    std::vector<Rate> forwards(25);
    dates[0] = Date(29,December,2008);   forwards[0] = 0.0025999342800;
    dates[1] = Date(5,January,2009);     forwards[1] = 0.0025999342800;
    dates[2] = Date(29,January,2009);    forwards[2] = 0.0053123275500;
    dates[3] = Date(27,February,2009);   forwards[3] = 0.0197049598721;
    dates[4] = Date(30,March,2009);      forwards[4] = 0.0220524845296;
    dates[5] = Date(29,June,2009);       forwards[5] = 0.0217076395643;
    dates[6] = Date(29,December,2009);   forwards[6] = 0.0230349627478;
    dates[7] = Date(29,December,2010);   forwards[7] = 0.0087631647476;
    dates[8] = Date(29,December,2011);   forwards[8] = 0.0219084299499;
    dates[9] = Date(31,December,2012);   forwards[9] = 0.0244798766219;
    dates[10] = Date(30,December,2013);  forwards[10] = 0.0267885498456;
    dates[11] = Date(29,December,2014);  forwards[11] = 0.0266922867562;
    dates[12] = Date(29,December,2015);  forwards[12] = 0.0271052126386;
    dates[13] = Date(29,December,2016);  forwards[13] = 0.0268829891648;
    dates[14] = Date(29,December,2017);  forwards[14] = 0.0264594744498;
    dates[15] = Date(31,December,2018);  forwards[15] = 0.0273450367424;
    dates[16] = Date(30,December,2019);  forwards[16] = 0.0294852614749;
    dates[17] = Date(29,December,2020);  forwards[17] = 0.0285556119719;
    dates[18] = Date(29,December,2021);  forwards[18] = 0.0305557764659;
    dates[19] = Date(29,December,2022);  forwards[19] = 0.0292244738422;
    dates[20] = Date(29,December,2023);  forwards[20] = 0.0263917004194;
    dates[21] = Date(29,December,2028);  forwards[21] = 0.0239626970243;
    dates[22] = Date(29,December,2033);  forwards[22] = 0.0216417108090;
    dates[23] = Date(29,December,2038);  forwards[23] = 0.0228343838422;
    dates[24] = Date(31,December,2199);  forwards[24] = 0.0228343838422;

    Handle<YieldTermStructure> r(
              ext::make_shared<ForwardCurve>(dates, forwards, Actual360()));

    Handle<BlackVolTermStructure> sigma(ext::make_shared<BlackConstantVol>(
                                 tomorrow, NullCalendar(), 21.685235548092248,
                                 Thirty360(Thirty360::BondBasis)));

    auto process =
        ext::make_shared<BlackProcess>(u,r,sigma);

    Handle<Quote> spread(ext::make_shared<SimpleQuote>(0.11498700678012874));

    Date issueDate(23, July, 2008);
    Date maturityDate(1, August, 2013);
    Calendar calendar = UnitedStates(UnitedStates::GovernmentBond);
    Schedule schedule = MakeSchedule().from(issueDate)
                                      .to(maturityDate)
                                      .withTenor(6*Months)
                                      .withCalendar(calendar)
                                      .withConvention(Unadjusted);
    Natural settlementDays = 3;
    ext::shared_ptr<Exercise> exercise =
        ext::make_shared<EuropeanExercise>(maturityDate);
    Real conversionRatio = 100.0/20.3175;
    std::vector<Rate> coupons(schedule.size()-1, 0.05);
    DayCounter dayCounter = Thirty360(Thirty360::BondBasis);
    CallabilitySchedule no_callability;
    DividendSchedule no_dividends;
    Real redemption = 100.0;

    ConvertibleFixedCouponBond bond(exercise, conversionRatio,
                                    no_callability,
                                    issueDate, settlementDays,
                                    coupons, dayCounter,
                                    schedule, redemption);
    bond.setPricingEngine(ext::make_shared<BinomialConvertibleEngine<CoxRossRubinstein> >(
        process, 600, spread, no_dividends));

    try {
        Real x = bond.NPV();  // should throw; if not, an INF was not detected.
        BOOST_FAIL("INF result was not detected: " << x << " returned");
    } catch (Error&) {
        // as expected. Do nothing.

        // Note: we're expecting an Error we threw, not just any
        // exception.  If something else is thrown, then there's
        // another problem and the test must fail.
    }
}

BOOST_AUTO_TEST_CASE(testConvertibleFloatingRateBondCouponPricerUpdates) {
    BOOST_TEST_MESSAGE("Testing convertible floater updates after a caplet volatility change...");

    const CommonVars vars;
    // Quarterly payments on a six-month index give a volatility-dependent timing adjustment.
    const Schedule schedule(vars.today + 3 * Months, vars.today + 4 * Years, 3 * Months,
                            vars.calendar, ModifiedFollowing, ModifiedFollowing,
                            DateGeneration::Forward, false);
    const auto index = ext::make_shared<Euribor6M>(vars.riskFreeRate);
    const auto exercise = ext::make_shared<EuropeanExercise>(schedule.endDate());
    const auto engine = ext::make_shared<BinomialConvertibleEngine<CoxRossRubinstein>>(
        vars.process, 101, vars.creditSpread);

    const auto makeBond = [&](const ext::shared_ptr<SimpleQuote>& quote) {
        auto bond = ext::make_shared<ConvertibleFloatingRateBond>(
            exercise, vars.conversionRatio, vars.no_callability, schedule.startDate(),
            vars.settlementDays, index, 2, std::vector<Spread>{0.001}, vars.dayCounter, schedule);
        const Handle<OptionletVolatilityStructure> volatility(
            ext::make_shared<ConstantOptionletVolatility>(
                vars.today, vars.calendar, ModifiedFollowing, Handle<Quote>(quote),
                vars.dayCounter));
        const auto pricer = ext::make_shared<BlackIborCouponPricer>(
            volatility, BlackIborCouponPricer::BivariateLognormal);
        setCouponPricer(bond->cashflows(), pricer);
        bond->setPricingEngine(engine);
        return bond;
    };

    const auto quote = ext::make_shared<SimpleQuote>(0.20);
    const auto bond = makeBond(quote);
    const Real before = bond->NPV();
    const Real fresh = makeBond(ext::make_shared<SimpleQuote>(0.40))->NPV();
    BOOST_REQUIRE_MESSAGE(std::fabs(Real(fresh - before)) > 1e-6,
                          "Caplet volatility should change the price of the convertible bond");

    Flag flag;
    flag.registerWith(bond);
    quote->setValue(0.40);
    BOOST_CHECK(flag.isUp());
    const Real moved = bond->NPV();
    QL_CHECK_SMALL(moved - fresh, 1e-10);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
