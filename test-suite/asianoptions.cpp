/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2003, 2004 Ferdinando Ametrano
 Copyright (C) 2005, 2007, 2008, 2017 StatPro Italia srl
 Copyright (C) 2009, 2011 Master IMAFA - Polytech'Nice Sophia - Université de Nice Sophia Antipolis
 Copyright (C) 2014 Bernd Lewerenz
 Copyright (C) 2020, 2021 Jack Gillett
 Copyright (C) 2021 Skandinaviska Enskilda Banken AB (publ)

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
#include <ql/experimental/asian/analytic_cont_geom_av_price_heston.hpp>
#include <ql/experimental/asian/analytic_discr_geom_av_price_heston.hpp>
#include <ql/experimental/exoticoptions/continuousarithmeticasianvecerengine.hpp>
#include <ql/instruments/asianoption.hpp>
#include <ql/instruments/europeanoption.hpp>
#include <ql/math/integrals/gaussianquadratures.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/pricingengines/asian/analytic_cont_geom_av_price.hpp>
#include <ql/pricingengines/asian/analytic_discr_geom_av_price.hpp>
#include <ql/pricingengines/asian/analytic_discr_geom_av_strike.hpp>
#include <ql/pricingengines/asian/choiasianengine.hpp>
#include <ql/pricingengines/asian/continuousarithmeticasianlevyengine.hpp>
#include <ql/pricingengines/asian/fdblackscholesasianengine.hpp>
#include <ql/pricingengines/asian/mc_discr_arith_av_price.hpp>
#include <ql/pricingengines/asian/mc_discr_arith_av_price_heston.hpp>
#include <ql/pricingengines/asian/mc_discr_arith_av_strike.hpp>
#include <ql/pricingengines/asian/mc_discr_geom_av_price.hpp>
#include <ql/pricingengines/asian/mc_discr_geom_av_price_heston.hpp>
#include <ql/pricingengines/asian/turnbullwakemanasianengine.hpp>
#include <ql/pricingengines/vanilla/analyticeuropeanengine.hpp>
#include <ql/shared_ptr.hpp>
#include <ql/termstructures/volatility/equityfx/blackconstantvol.hpp>
#include <ql/termstructures/volatility/equityfx/blackvariancecurve.hpp>
#include <ql/termstructures/yield/zerocurve.hpp>
#include <ql/termstructures/yield/zerospreadedtermstructure.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <ql/time/daycounters/thirty360.hpp>
#include <ql/utilities/dataformatters.hpp>
#include <ql/time/calendars/target.hpp>
#include <cmath>
#include <map>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(AsianOptionTests)

#undef REPORT_FAILURE
#define REPORT_FAILURE(greekName, averageType, \
                       runningAccumulator, pastFixings, \
                       fixingDates, payoff, exercise, s, q, r, today, v, \
                       expected, calculated, tolerance) \
    BOOST_ERROR( \
        exerciseTypeToString(exercise) \
        << " Asian option with " \
        << averageTypeToString(averageType) << " and " \
        << payoffTypeToString(payoff) << " payoff:\n" \
        << "    running variable: " \
        << io::checknull(runningAccumulator) << "\n" \
        << "    past fixings:     " \
        << io::checknull(pastFixings) << "\n" \
        << "    future fixings:   " << fixingDates.size() << "\n" \
        << "    underlying value: " << s << "\n" \
        << "    strike:           " << payoff->strike() << "\n" \
        << "    dividend yield:   " << io::rate(q) << "\n" \
        << "    risk-free rate:   " << io::rate(r) << "\n" \
        << "    reference date:   " << today << "\n" \
        << "    maturity:         " << exercise->lastDate() << "\n" \
        << "    volatility:       " << io::volatility(v) << "\n\n" \
        << "    expected   " << greekName << ": " << expected << "\n" \
        << "    calculated " << greekName << ": " << calculated << "\n"\
        << "    error:            " << std::fabs(expected-calculated) \
        << "\n" \
        << "    tolerance:        " << tolerance);


std::string averageTypeToString(Average::Type averageType) {

    if (averageType == Average::Geometric)
        return "Geometric Averaging";
    else if (averageType == Average::Arithmetic)
        return "Arithmetic Averaging";
    else
        QL_FAIL("unknown averaging");
}

struct DiscreteAverageData {
    Option::Type type;
    Real underlying;
    Real strike;
    Rate dividendYield;
    Rate riskFreeRate;
    Time first;
    Time length;
    Size fixings;
    Volatility volatility;
    bool controlVariate;
    Real result;
};

struct ContinuousAverageData {
    Option::Type type;
    Real spot;
    Real currentAverage;
    Real strike;
    Rate dividendYield;
    Rate riskFreeRate;
    Volatility volatility;
    Natural length;
    Natural elapsed;
    Real result;
};

struct DiscreteAverageDataTermStructure {
    Option::Type type;
    Real underlying;
    Real strike;
    Rate b;
    Rate riskFreeRate;
    Time first; // t1
    Time expiry;
    Size fixings;
    Volatility volatility;
    std::string slope;
    Real result;
};

struct VecerData {
    Real spot;
    Rate riskFreeRate;
    Volatility volatility;
    Real strike;
    Natural length;
    Real result;
    Real tolerance;
};


BOOST_AUTO_TEST_CASE(testAnalyticContinuousGeometricAveragePrice) {

    BOOST_TEST_MESSAGE(
             "Testing analytic continuous geometric average-price Asians...");

    // data from "Option Pricing Formulas", Haug, pag.96-97

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(80.0);
    auto qRate = ext::make_shared<SimpleQuote>(-0.03);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.05);
    auto rTS = flatRate(today, rRate, dc);
    auto vol = ext::make_shared<SimpleQuote>(0.20);
    auto volTS = flatVol(today, vol, dc);

    ext::shared_ptr<BlackScholesMertonProcess> stochProcess(new
        BlackScholesMertonProcess(Handle<Quote>(spot),
                                  Handle<YieldTermStructure>(qTS),
                                  Handle<YieldTermStructure>(rTS),
                                  Handle<BlackVolTermStructure>(volTS)));

    ext::shared_ptr<PricingEngine> engine(new
            AnalyticContinuousGeometricAveragePriceAsianEngine(stochProcess));

    Average::Type averageType = Average::Geometric;
    Option::Type type = Option::Put;
    Real strike = 85.0;
    Date exerciseDate = today + 90;

    Size pastFixings = Null<Size>();
    Real runningAccumulator = Null<Real>();

    ext::shared_ptr<StrikedTypePayoff> payoff(
                                        new PlainVanillaPayoff(type, strike));

    ext::shared_ptr<Exercise> exercise(new EuropeanExercise(exerciseDate));

    ContinuousAveragingAsianOption option(averageType, payoff, exercise);
    option.setPricingEngine(engine);

    Real calculated = option.NPV();
    Real expected = 4.6922;
    Real tolerance = 1.0e-4;
    if (std::fabs(calculated-expected) > tolerance) {
        REPORT_FAILURE("value", averageType, runningAccumulator, pastFixings,
                       std::vector<Date>(), payoff, exercise, spot->value(),
                       qRate->value(), rRate->value(), today,
                       vol->value(), expected, calculated, tolerance);
    }

    // trying to approximate the continuous version with the discrete version
    runningAccumulator = 1.0;
    pastFixings = 0;
    std::vector<Date> fixingDates(exerciseDate-today+1);
    for (Size i=0; i<fixingDates.size(); i++) {
        fixingDates[i] = today + i;
    }
    ext::shared_ptr<PricingEngine> engine2(new
              AnalyticDiscreteGeometricAveragePriceAsianEngine(stochProcess));
    DiscreteAveragingAsianOption option2(averageType,
                                         runningAccumulator, pastFixings,
                                         fixingDates,
                                         payoff,
                                         exercise);
    option2.setPricingEngine(engine2);

    calculated = option2.NPV();
    tolerance = 3.0e-3;
    if (std::fabs(calculated-expected) > tolerance) {
        REPORT_FAILURE("value", averageType, runningAccumulator, pastFixings,
                       fixingDates, payoff, exercise, spot->value(),
                       qRate->value(), rRate->value(), today,
                       vol->value(), expected, calculated, tolerance);
    }

}

BOOST_AUTO_TEST_CASE(testAnalyticContinuousGeometricAveragePriceGreeks) {

    BOOST_TEST_MESSAGE(
       "Testing analytic continuous geometric average-price Asian greeks...");

    std::map<std::string,Real> calculated, expected, tolerance;
    tolerance["delta"]  = 1.0e-5;
    tolerance["gamma"]  = 1.0e-5;
    tolerance["theta"]  = 1.0e-5;
    tolerance["rho"]    = 1.0e-5;
    tolerance["divRho"] = 1.0e-5;
    tolerance["vega"]   = 1.0e-5;

    Option::Type types[] = { Option::Call, Option::Put };
    Real underlyings[] = { 100.0 };
    Real strikes[] = { 90.0, 100.0, 110.0 };
    Rate qRates[] = { 0.04, 0.05, 0.06 };
    Rate rRates[] = { 0.01, 0.05, 0.15 };
    Integer lengths[] = { 1, 2 };
    Volatility vols[] = { 0.11, 0.50, 1.20 };

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();
    Settings::instance().evaluationDate() = today;

    auto spot = ext::make_shared<SimpleQuote>(0.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    Handle<YieldTermStructure> qTS(flatRate(qRate, dc));
    auto rRate = ext::make_shared<SimpleQuote>(0.0);
    Handle<YieldTermStructure> rTS(flatRate(rRate, dc));
    auto vol = ext::make_shared<SimpleQuote>(0.0);
    Handle<BlackVolTermStructure> volTS(flatVol(vol, dc));

    ext::shared_ptr<BlackScholesMertonProcess> process(
         new BlackScholesMertonProcess(Handle<Quote>(spot), qTS, rTS, volTS));

    for (auto& type : types) {
        for (Real strike : strikes) {
            for (int length : lengths) {

                ext::shared_ptr<EuropeanExercise> maturity(
                    new EuropeanExercise(today + length * Years));

                auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);

                ext::shared_ptr<PricingEngine> engine(
                    new AnalyticContinuousGeometricAveragePriceAsianEngine(process));

                ContinuousAveragingAsianOption option(Average::Geometric, payoff, maturity);
                option.setPricingEngine(engine);

                Size pastFixings = Null<Size>();
                Real runningAverage = Null<Real>();

                for (Real u : underlyings) {
                    for (Real m : qRates) {
                        for (Real n : rRates) {
                            for (Real v : vols) {

                                Rate q = m, r = n;
                                spot->setValue(u);
                                qRate->setValue(q);
                                rRate->setValue(r);
                                vol->setValue(v);

                                Real value = option.NPV();
                                calculated["delta"] = option.delta();
                                calculated["gamma"] = option.gamma();
                                calculated["theta"] = option.theta();
                                calculated["rho"] = option.rho();
                                calculated["divRho"] = option.dividendRho();
                                calculated["vega"] = option.vega();

                                if (value > spot->value() * 1.0e-5) {
                                    // perturb spot and get delta and gamma
                                    Real du = u * 1.0e-4;
                                    spot->setValue(u + du);
                                    Real value_p = option.NPV(), delta_p = option.delta();
                                    spot->setValue(u - du);
                                    Real value_m = option.NPV(), delta_m = option.delta();
                                    spot->setValue(u);
                                    expected["delta"] = (value_p - value_m) / (2 * du);
                                    expected["gamma"] = (delta_p - delta_m) / (2 * du);

                                    // perturb rates and get rho and dividend rho
                                    Spread dr = r * 1.0e-4;
                                    rRate->setValue(r + dr);
                                    value_p = option.NPV();
                                    rRate->setValue(r - dr);
                                    value_m = option.NPV();
                                    rRate->setValue(r);
                                    expected["rho"] = (value_p - value_m) / (2 * dr);

                                    Spread dq = q * 1.0e-4;
                                    qRate->setValue(q + dq);
                                    value_p = option.NPV();
                                    qRate->setValue(q - dq);
                                    value_m = option.NPV();
                                    qRate->setValue(q);
                                    expected["divRho"] = (value_p - value_m) / (2 * dq);

                                    // perturb volatility and get vega
                                    Volatility dv = v * 1.0e-4;
                                    vol->setValue(v + dv);
                                    value_p = option.NPV();
                                    vol->setValue(v - dv);
                                    value_m = option.NPV();
                                    vol->setValue(v);
                                    expected["vega"] = (value_p - value_m) / (2 * dv);

                                    // perturb date and get theta
                                    Time dT = dc.yearFraction(today - 1, today + 1);
                                    Settings::instance().evaluationDate() = today - 1;
                                    value_m = option.NPV();
                                    Settings::instance().evaluationDate() = today + 1;
                                    value_p = option.NPV();
                                    Settings::instance().evaluationDate() = today;
                                    expected["theta"] = (value_p - value_m) / dT;

                                    // compare
                                    std::map<std::string, Real>::iterator it;
                                    for (it = calculated.begin(); it != calculated.end(); ++it) {
                                        std::string greek = it->first;
                                        Real expct = expected[greek], calcl = calculated[greek],
                                             tol = tolerance[greek];
                                        Real error = relativeError(expct, calcl, u);
                                        if (error > tol) {
                                            REPORT_FAILURE(greek, Average::Geometric,
                                                           runningAverage, pastFixings,
                                                           std::vector<Date>(), payoff, maturity, u,
                                                           q, r, today, v, expct, calcl, tol);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAveragePrice) {

    BOOST_TEST_MESSAGE(
               "Testing analytic discrete geometric average-price Asians...");

    // data from "Implementing Derivatives Model",
    // Clewlow, Strickland, p.118-123

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.03);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.06);
    auto rTS = flatRate(today, rRate, dc);
    auto vol = ext::make_shared<SimpleQuote>(0.20);
    auto volTS = flatVol(today, vol, dc);

    ext::shared_ptr<BlackScholesMertonProcess> stochProcess(new
        BlackScholesMertonProcess(Handle<Quote>(spot),
                                  Handle<YieldTermStructure>(qTS),
                                  Handle<YieldTermStructure>(rTS),
                                  Handle<BlackVolTermStructure>(volTS)));

    ext::shared_ptr<PricingEngine> engine(
          new AnalyticDiscreteGeometricAveragePriceAsianEngine(stochProcess));

    Average::Type averageType = Average::Geometric;
    Real runningAccumulator = 1.0;
    Size pastFixings = 0;
    Size futureFixings = 10;
    Option::Type type = Option::Call;
    Real strike = 100.0;
    ext::shared_ptr<StrikedTypePayoff> payoff(
                                        new PlainVanillaPayoff(type, strike));

    Date exerciseDate = today + 360;
    ext::shared_ptr<Exercise> exercise(new EuropeanExercise(exerciseDate));

    std::vector<Date> fixingDates(futureFixings);
    auto dt = (Integer)std::lround(360.0 / futureFixings);
    fixingDates[0] = today + dt;
    for (Size j=1; j<futureFixings; j++)
        fixingDates[j] = fixingDates[j-1] + dt;

    DiscreteAveragingAsianOption option(averageType, runningAccumulator,
                                        pastFixings, fixingDates,
                                        payoff, exercise);
    option.setPricingEngine(engine);

    Real calculated = option.NPV();
    Real expected = 5.3425606635;
    Real tolerance = 1e-10;
    if (std::fabs(calculated-expected) > tolerance) {
        REPORT_FAILURE("value", averageType, runningAccumulator, pastFixings,
                       fixingDates, payoff, exercise, spot->value(),
                       qRate->value(), rRate->value(), today,
                       vol->value(), expected, calculated, tolerance);
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAveragePriceNonFlatRates) {
    BOOST_TEST_MESSAGE("Testing geometric average-price Asians on a non-flat risk-free curve...");

    Date today = Settings::instance().evaluationDate();
    DayCounter dc = Actual360();
    auto exercise = ext::make_shared<EuropeanExercise>(today + 360);
    // The zero rate to maturity is 6%, as on a flat curve, but the rate to the first fixing is 1%.
    auto riskFree = ext::make_shared<ZeroCurve>(
        std::vector<Date>({today, today + 180, today + 360}),
        std::vector<Rate>({0.01, 0.01, 0.06}), dc);
    auto dividends = flatRate(today, 0.03, dc);
    Real forward1 = 100.0*dividends->discount(today + 180)/riskFree->discount(today + 180);
    Real forward2 = 100.0*dividends->discount(today + 360)/riskFree->discount(today + 360);
    Time t1 = dc.yearFraction(today, today + 180);
    Time t2 = dc.yearFraction(today, today + 360);

    for (Volatility sigma : {0.0, 0.2}) {
        auto process = ext::make_shared<BlackScholesMertonProcess>(
            Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)),
            Handle<YieldTermStructure>(dividends), Handle<YieldTermStructure>(riskFree),
            Handle<BlackVolTermStructure>(flatVol(today, sigma, dc)));
        auto engine = ext::make_shared<AnalyticDiscreteGeometricAveragePriceAsianEngine>(process);
        // log G = (log S(t1) + log S(t2))/2 is normal, and each log S(t_i) is centred
        // on the forward to its own fixing date.
        Real variance = sigma*sigma*(3.0*t1 + t2)/4.0;
        Real mean = 0.5*(std::log(forward1) + std::log(forward2)) - sigma*sigma*(t1 + t2)/4.0;
        Real forwardAverage = std::exp(mean + 0.5*variance);
        // With zero volatility, the average is between the strike and the one
        // obtained by drifting both fixings with the zero rate to maturity.
        Real strike = 101.5;
        for (Option::Type type : {Option::Call, Option::Put}) {
            auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);
            DiscreteAveragingAsianOption option(Average::Geometric, 1.0, 0,
                                              {today + 180, today + 360}, payoff, exercise);
            option.setPricingEngine(engine);
            Real expected = blackFormula(type, strike, forwardAverage, std::sqrt(variance),
                                         riskFree->discount(today + 360));
            QL_CHECK_SMALL(option.NPV()-expected, 1e-12);
        }
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAveragePriceDayCounters) {
    BOOST_TEST_MESSAGE("Testing geometric average-price Asian day-counter invariance...");

    Date today = Settings::instance().evaluationDate();
    auto exercise = ext::make_shared<EuropeanExercise>(today + 360);
    std::vector<Date> fixingDates = {today + 36, today + 90, today + 180, today + 360};
    DayCounter dc[] = {Actual360(), Actual365Fixed()};
    Real scale[] = {1.0, 365.0/360.0};
    auto engine = [&](Size r, Size q, Size v) -> ext::shared_ptr<PricingEngine> {
        auto process = ext::make_shared<BlackScholesMertonProcess>(
            Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)),
            Handle<YieldTermStructure>(flatRate(today, 0.03*scale[q], dc[q])),
            Handle<YieldTermStructure>(flatRate(today, 0.06*scale[r], dc[r])),
            Handle<BlackVolTermStructure>(flatVol(today, 0.20*std::sqrt(scale[v]), dc[v])));
        return ext::make_shared<AnalyticDiscreteGeometricAveragePriceAsianEngine>(process);
    };
    for (Option::Type type : {Option::Call, Option::Put}) {
        auto payoff = ext::make_shared<PlainVanillaPayoff>(type, 100.0);
        DiscreteAveragingAsianOption option(Average::Geometric, 1.0, 0, fixingDates,
                                          payoff, exercise);
        option.setPricingEngine(engine(0, 0, 0));
        Real expected = option.NPV();
        // vary the clocks separately: changing all three together can mask mixed clocks
        for (Size r = 0; r < 2; ++r) {
            for (Size q = 0; q < 2; ++q) {
                for (Size v = 0; v < 2; ++v) {
                    BOOST_TEST_CONTEXT("r=" << dc[r] << ", q=" << dc[q] << ", vol=" << dc[v]) {
                        option.setPricingEngine(engine(r, q, v));
                        QL_CHECK_CLOSE(option.NPV(), expected, 1e-8);
                    }
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAveragePriceRhoDayCounters) {
    BOOST_TEST_MESSAGE("Testing geometric average-price Asian rho with different day counters...");

    Date today = Settings::instance().evaluationDate();
    // rates and dividends on Actual/365 (Fixed), volatility on Actual/360
    DayCounter dc = Actual365Fixed();
    Handle<YieldTermStructure> riskFree(ext::make_shared<ZeroCurve>(
        std::vector<Date>({today, today + 360, today + 1800}),
        std::vector<Rate>({0.02, 0.02, 0.04}), dc));
    Handle<YieldTermStructure> dividends(flatRate(today, 0.02, dc));
    Handle<Quote> spot(ext::make_shared<SimpleQuote>(100.0));
    Handle<BlackVolTermStructure> volatility(flatVol(today, 0.25, Actual360()));

    std::vector<Date> fixingDates;
    for (Integer j=1; j<=20; j++)
        fixingDates.push_back(today + 90*j);
    auto exercise = ext::make_shared<EuropeanExercise>(fixingDates.back());

    Spread h = 1.0e-5;
    for (Option::Type type : {Option::Call, Option::Put}) {
        DiscreteAveragingAsianOption option(Average::Geometric, 1.0, 0, fixingDates,
                                            ext::make_shared<PlainVanillaPayoff>(type, 100.0),
                                            exercise);
        auto price = [&](const Handle<YieldTermStructure>& r,
                         const Handle<YieldTermStructure>& q) -> Real {
            option.setPricingEngine(
                ext::make_shared<AnalyticDiscreteGeometricAveragePriceAsianEngine>(
                    ext::make_shared<BlackScholesMertonProcess>(spot, q, r, volatility)));
            return option.NPV();
        };
        auto shifted = [](const Handle<YieldTermStructure>& curve,
                          Spread spread) -> Handle<YieldTermStructure> {
            return Handle<YieldTermStructure>(ext::make_shared<ZeroSpreadedTermStructure>(
                curve, Handle<Quote>(ext::make_shared<SimpleQuote>(spread))));
        };

        // central differences under a parallel shift of the continuous zero rates
        Real expectedRho = (price(shifted(riskFree, h), dividends) -
                            price(shifted(riskFree, -h), dividends)) / (2.0*h);
        Real expectedDividendRho = (price(riskFree, shifted(dividends, h)) -
                                    price(riskFree, shifted(dividends, -h))) / (2.0*h);
        price(riskFree, dividends);
        QL_CHECK_CLOSE_FRACTION(option.rho(), expectedRho, 1.0e-6);
        QL_CHECK_CLOSE_FRACTION(option.dividendRho(), expectedDividendRho, 1.0e-6);
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAveragePriceDividendCurveAnchor) {
    BOOST_TEST_MESSAGE("Testing geometric average-price Asians with a dividend curve "
                       "anchored away from the spot date...");

    // month ends make 30/360 times non-additive, so that dividend rho must use
    // times measured on the dividend curve's own clock
    Date today(31, July, 2025);
    Settings::instance().evaluationDate() = today;
    DayCounter dc = Actual365Fixed();
    Handle<Quote> spot(ext::make_shared<SimpleQuote>(100.0));
    Handle<YieldTermStructure> riskFree(flatRate(today, 0.03, dc));
    auto price = [&](const Handle<YieldTermStructure>& dividends, Volatility vol,
                     const std::vector<Date>& fixingDates) {
        auto option = ext::make_shared<DiscreteAveragingAsianOption>(
            Average::Geometric, 1.0, 0, fixingDates,
            ext::make_shared<PlainVanillaPayoff>(Option::Call, 95.0),
            ext::make_shared<EuropeanExercise>(fixingDates.back() + 180));
        option->setPricingEngine(ext::make_shared<AnalyticDiscreteGeometricAveragePriceAsianEngine>(
            ext::make_shared<BlackScholesMertonProcess>(
                spot, dividends, riskFree,
                Handle<BlackVolTermStructure>(flatVol(today, vol, dc)))));
        return option;
    };

    // a single fixing today at zero volatility is the spot, wherever the dividend curve starts
    for (Integer shift : {-2, 2}) {
        BOOST_TEST_CONTEXT("dividend curve anchored " << shift << " days from today") {
            Handle<YieldTermStructure> dividends(flatRate(today + shift, 0.04, dc));
            auto option = price(dividends, 0.0, {today});
            Real expected = 5.0 * riskFree->discount(today + 180);
            QL_CHECK_CLOSE(option->NPV(), expected, 1.0e-10);
            QL_CHECK_SMALL(option->dividendRho(), 1.0e-10);
        }
    }

    std::vector<Date> fixingDates;
    for (Integer j=1; j<=6; j++)
        fixingDates.push_back(Date::endOfMonth(today + j*Months));

    // with flat curves, anchoring the dividend curve before today changes nothing
    Real expected = price(Handle<YieldTermStructure>(flatRate(today, 0.04, dc)), 0.25,
                          fixingDates)->NPV();
    Real calculated = price(Handle<YieldTermStructure>(flatRate(today - 2, 0.04, dc)), 0.25,
                            fixingDates)->NPV();
    QL_CHECK_CLOSE(calculated, expected, 1.0e-10);

    // dividend rho against a parallel shift of a 30/360 dividend curve anchored before today
    Handle<YieldTermStructure> dividends(
        flatRate(today - 2, 0.04, Thirty360(Thirty360::BondBasis)));
    auto shifted = [&](Spread spread) {
        return Handle<YieldTermStructure>(ext::make_shared<ZeroSpreadedTermStructure>(
            dividends, Handle<Quote>(ext::make_shared<SimpleQuote>(spread))));
    };
    Spread h = 1.0e-5;
    Real expectedDividendRho = (price(shifted(h), 0.25, fixingDates)->NPV() -
                                price(shifted(-h), 0.25, fixingDates)->NPV()) / (2.0*h);
    QL_CHECK_CLOSE_FRACTION(price(dividends, 0.25, fixingDates)->dividendRho(),
                            expectedDividendRho, 1.0e-6);
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAverageStrike) {

    BOOST_TEST_MESSAGE(
              "Testing analytic discrete geometric average-strike Asians...");

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.03);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.06);
    auto rTS = flatRate(today, rRate, dc);
    auto vol = ext::make_shared<SimpleQuote>(0.20);
    auto volTS = flatVol(today, vol, dc);

    ext::shared_ptr<BlackScholesMertonProcess> stochProcess(new
        BlackScholesMertonProcess(Handle<Quote>(spot),
                                  Handle<YieldTermStructure>(qTS),
                                  Handle<YieldTermStructure>(rTS),
                                  Handle<BlackVolTermStructure>(volTS)));

    ext::shared_ptr<PricingEngine> engine(
          new AnalyticDiscreteGeometricAverageStrikeAsianEngine(stochProcess));

    Average::Type averageType = Average::Geometric;
    Real runningAccumulator = 1.0;
    Size pastFixings = 0;
    Size futureFixings = 10;
    Option::Type type = Option::Call;
    Real strike = 100.0;
    ext::shared_ptr<StrikedTypePayoff> payoff(
                                        new PlainVanillaPayoff(type, strike));

    Date exerciseDate = today + 360;
    ext::shared_ptr<Exercise> exercise(new EuropeanExercise(exerciseDate));

    std::vector<Date> fixingDates(futureFixings);
    auto dt = (Integer)std::lround(360.0 / futureFixings);
    fixingDates[0] = today + dt;
    for (Size j=1; j<futureFixings; j++)
        fixingDates[j] = fixingDates[j-1] + dt;

    DiscreteAveragingAsianOption option(averageType, runningAccumulator,
                                        pastFixings, fixingDates,
                                        payoff, exercise);
    option.setPricingEngine(engine);

    Real calculated = option.NPV();
    // Joint lognormal moments: E[ln G] = ln S + (r-q-sigma^2/2)*mean(t_i),
    // Var[ln G] = sigma^2/N^2 * sum_ij min(t_i,t_j), Cov[ln S_T, ln G] = sigma^2*mean(t_i);
    // the call is D_r(T)*(F_T*N(d1) - E[G]*N(d2)).
    Real expected = 4.95620;
    Real tolerance = 1e-5;
    if (std::fabs(calculated-expected) > tolerance) {
        REPORT_FAILURE("value", averageType, runningAccumulator, pastFixings,
                       fixingDates, payoff, exercise, spot->value(),
                       qRate->value(), rRate->value(), today,
                       vol->value(), expected, calculated, tolerance);
    }
}

ext::shared_ptr<PricingEngine> geometricAverageStrikeEngine(
    const Date& today, Rate r = 0.06, Rate q = 0.03, Volatility vol = 0.20,
    const DayCounter& rdc = Actual360(), const DayCounter& qdc = Actual360(),
    const DayCounter& vdc = Actual360()) {
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)),
        Handle<YieldTermStructure>(flatRate(today, q, qdc)),
        Handle<YieldTermStructure>(flatRate(today, r, rdc)),
        Handle<BlackVolTermStructure>(flatVol(today, vol, vdc)));
    return ext::make_shared<AnalyticDiscreteGeometricAverageStrikeAsianEngine>(process);
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAverageStrikeForwardStart) {
    BOOST_TEST_MESSAGE("Testing geometric average-strike Asians with a delayed first fixing...");

    Date today = Settings::instance().evaluationDate();
    auto exercise = ext::make_shared<EuropeanExercise>(today + 360);
    auto engine = geometricAverageStrikeEngine(today);
    Real r = 0.06, q = 0.03, sigma = 0.20, t1 = 0.5, T = 1.0;
    Real forward = std::exp((r-q)*(T-t1));
    Real discount = std::exp(-r*(T-t1));
    for (Option::Type type : {Option::Call, Option::Put}) {
        auto payoff = ext::make_shared<PlainVanillaPayoff>(type, 100.0);
        DiscreteAveragingAsianOption option(Average::Geometric, 1.0, 0, {today + 180},
                                          payoff, exercise);
        option.setPricingEngine(engine);
        Real expected = 100.0*std::exp(-q*t1)*
            blackFormula(type, 1.0, forward, sigma*std::sqrt(T-t1), discount);
        QL_CHECK_SMALL(option.NPV()-expected, 1e-12);
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAverageStrikeAtMaturity) {
    BOOST_TEST_MESSAGE("Testing geometric average-strike Asians with fixings at maturity...");

    Date today = Settings::instance().evaluationDate();
    auto engine = geometricAverageStrikeEngine(today);
    // 157 days gives year fractions whose rounding must not leave a spurious variance.
    for (Integer days : {157, 360}) {
        auto exercise = ext::make_shared<EuropeanExercise>(today + days);
        for (Size n : {1, 3, 7}) {
            for (Option::Type type : {Option::Call, Option::Put}) {
                auto payoff = ext::make_shared<PlainVanillaPayoff>(type, 100.0);
                DiscreteAveragingAsianOption option(Average::Geometric, 1.0, 0,
                                                  std::vector<Date>(n, today + days), payoff,
                                                  exercise);
                option.setPricingEngine(engine);
                Real calculated = option.NPV();
                BOOST_CHECK(std::isfinite(calculated));
                QL_CHECK_SMALL(calculated, 1e-12);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAverageStrikeDayCounters) {
    BOOST_TEST_MESSAGE("Testing geometric average-strike Asian day-counter invariance...");

    Date today = Settings::instance().evaluationDate();
    auto exercise = ext::make_shared<EuropeanExercise>(today + 360);
    std::vector<Date> fixingDates = {today + 36, today + 90, today + 180, today + 360};
    DayCounter dc[] = {Actual360(), Actual365Fixed()};
    Real scale[] = {1.0, 365.0/360.0};
    for (Option::Type type : {Option::Call, Option::Put}) {
        auto payoff = ext::make_shared<PlainVanillaPayoff>(type, 100.0);
        DiscreteAveragingAsianOption option(Average::Geometric, 1.0, 0, fixingDates,
                                          payoff, exercise);
        option.setPricingEngine(geometricAverageStrikeEngine(today));
        Real expected = option.NPV();
        // Also vary clocks separately: changing all three together can mask mixed clocks.
        for (Size r = 0; r < 2; ++r) {
            for (Size q = 0; q < 2; ++q) {
                for (Size v = 0; v < 2; ++v) {
                    BOOST_TEST_CONTEXT("r=" << dc[r] << ", q=" << dc[q] << ", vol=" << dc[v]) {
                        option.setPricingEngine(geometricAverageStrikeEngine(
                            today, 0.06*scale[r], 0.03*scale[q], 0.20*std::sqrt(scale[v]),
                            dc[r], dc[q], dc[v]));
                        QL_CHECK_CLOSE(option.NPV(), expected, 1e-8);
                    }
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAverageStrikeFirstFixingToday) {
    BOOST_TEST_MESSAGE("Testing geometric average-strike Asians with the first fixing today...");

    Date today = Settings::instance().evaluationDate();
    auto exercise = ext::make_shared<EuropeanExercise>(today + 360);
    auto engine = geometricAverageStrikeEngine(today);
    std::vector<Date> fixingDates = {today, today + 90, today + 180, today + 270, today + 360};
    // The old formula for t_i = 0, 1/4, 1/2, 3/4, 1 has mean(t_i) = 1/2,
    // Var[ln G] = 0.3*sigma^2 and Cov[ln S_T, ln G] = 0.5*sigma^2.
    Real sigma2 = 0.20*0.20;
    Real variance = 0.3*sigma2, covariance = 0.5*sigma2;
    Real meanLog = std::log(100.0) + (0.06-0.03-0.5*sigma2)*0.5;
    for (Option::Type type : {Option::Call, Option::Put}) {
        auto payoff = ext::make_shared<PlainVanillaPayoff>(type, 100.0);
        DiscreteAveragingAsianOption option(Average::Geometric, 1.0, 0, fixingDates,
                                          payoff, exercise);
        option.setPricingEngine(engine);
        Real expected = blackFormula(type, std::exp(meanLog+variance/2.0),
                                    100.0*std::exp(0.06-0.03),
                                    std::sqrt(variance+sigma2-2.0*covariance), std::exp(-0.06));
        QL_CHECK_SMALL(option.NPV()-expected, 1e-12);
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAverageStrikeZeroVolatility) {
    BOOST_TEST_MESSAGE("Testing geometric average-strike Asians with zero volatility...");

    Date today = Settings::instance().evaluationDate();
    auto exercise = ext::make_shared<EuropeanExercise>(today + 360);
    for (Rate r : {0.06, 0.03, -0.02}) {
        for (Volatility vol : {0.0, 1e-14}) {
            auto engine = geometricAverageStrikeEngine(today, r, 0.03, vol);
            for (Option::Type type : {Option::Call, Option::Put}) {
                auto payoff = ext::make_shared<PlainVanillaPayoff>(type, 100.0);
                DiscreteAveragingAsianOption option(Average::Geometric, 1.0, 0,
                                                  {today + 180, today + 360}, payoff, exercise);
                option.setPricingEngine(engine);
                // Deterministic G averages the forwards at t = 1/2 and t = 1.
                Real forward = 100.0*std::exp(r-0.03);
                Real average = 100.0*std::exp((r-0.03)*0.75);
                Real expected = std::exp(-r)*std::max(Real(type)*(forward-average), Real(0.0));
                QL_CHECK_SMALL(option.NPV()-expected, 1e-12);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAverageStrikeSmallVolatility) {
    BOOST_TEST_MESSAGE("Testing geometric average-strike Asians with a tiny volatility...");

    Date today = Settings::instance().evaluationDate();
    auto exercise = ext::make_shared<EuropeanExercise>(today + 360);
    Volatility vol = 1e-9;
    auto engine = geometricAverageStrikeEngine(today, 0.03, 0.03, vol);
    for (Option::Type type : {Option::Call, Option::Put}) {
        auto payoff = ext::make_shared<PlainVanillaPayoff>(type, 100.0);
        DiscreteAveragingAsianOption option(Average::Geometric, 1.0, 0, {today}, payoff,
                                          exercise);
        option.setPricingEngine(engine);
        // With the only fixing today G = S: an at-the-money option worth about 3.9e-8.
        Real expected = blackFormula(type, 100.0, 100.0, vol, std::exp(-0.03));
        QL_CHECK_CLOSE(option.NPV(), expected, 1e-2);
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAverageStrikeNonFlatRates) {
    BOOST_TEST_MESSAGE("Testing geometric average-strike Asians on a non-flat risk-free curve...");

    Date today = Settings::instance().evaluationDate();
    DayCounter dc = Actual360();
    auto exercise = ext::make_shared<EuropeanExercise>(today + 360);
    // The zero rate to maturity is 6%, as on a flat curve, but the rate to the first fixing is 1%.
    auto riskFree = ext::make_shared<ZeroCurve>(
        std::vector<Date>({today, today + 180, today + 360}),
        std::vector<Rate>({0.01, 0.01, 0.06}), dc);
    auto dividends = flatRate(today, 0.03, dc);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)),
        Handle<YieldTermStructure>(dividends), Handle<YieldTermStructure>(riskFree),
        Handle<BlackVolTermStructure>(flatVol(today, 0.0, dc)));
    auto engine = ext::make_shared<AnalyticDiscreteGeometricAverageStrikeAsianEngine>(process);
    // With zero volatility G is the geometric mean of the forwards to the two fixings.
    Real forward1 = 100.0*dividends->discount(today + 180)/riskFree->discount(today + 180);
    Real forward2 = 100.0*dividends->discount(today + 360)/riskFree->discount(today + 360);
    Real average = std::sqrt(forward1*forward2);
    for (Option::Type type : {Option::Call, Option::Put}) {
        auto payoff = ext::make_shared<PlainVanillaPayoff>(type, 100.0);
        DiscreteAveragingAsianOption option(Average::Geometric, 1.0, 0,
                                          {today + 180, today + 360}, payoff, exercise);
        option.setPricingEngine(engine);
        Real expected = riskFree->discount(today + 360) *
                        std::max(Real(type)*(forward2-average), Real(0.0));
        QL_CHECK_SMALL(option.NPV()-expected, 1e-12);
    }
}

BOOST_AUTO_TEST_CASE(testMCDiscreteGeometricAveragePrice) {

    BOOST_TEST_MESSAGE(
            "Testing Monte Carlo discrete geometric average-price Asians...");

    // data from "Implementing Derivatives Model",
    // Clewlow, Strickland, p.118-123

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.03);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.06);
    auto rTS = flatRate(today, rRate, dc);
    auto vol = ext::make_shared<SimpleQuote>(0.20);
    auto volTS = flatVol(today, vol, dc);

    ext::shared_ptr<BlackScholesMertonProcess> stochProcess(new
        BlackScholesMertonProcess(Handle<Quote>(spot),
                                  Handle<YieldTermStructure>(qTS),
                                  Handle<YieldTermStructure>(rTS),
                                  Handle<BlackVolTermStructure>(volTS)));

    Real tolerance = 4.0e-3;

    ext::shared_ptr<PricingEngine> engine =
        MakeMCDiscreteGeometricAPEngine<LowDiscrepancy>(stochProcess)
        .withSamples(8191);

    Average::Type averageType = Average::Geometric;
    Real runningAccumulator = 1.0;
    Size pastFixings = 0;
    Size futureFixings = 10;
    Option::Type type = Option::Call;
    Real strike = 100.0;
    ext::shared_ptr<StrikedTypePayoff> payoff(
                                        new PlainVanillaPayoff(type, strike));

    Date exerciseDate = today + 360;
    ext::shared_ptr<Exercise> exercise(new EuropeanExercise(exerciseDate));

    std::vector<Date> fixingDates(futureFixings);
    auto dt = (Integer)std::lround(360.0 / futureFixings);
    fixingDates[0] = today + dt;
    for (Size j=1; j<futureFixings; j++)
        fixingDates[j] = fixingDates[j-1] + dt;

    DiscreteAveragingAsianOption option(averageType, runningAccumulator,
                                        pastFixings, fixingDates,
                                        payoff, exercise);
    option.setPricingEngine(engine);

    Real calculated = option.NPV();

    ext::shared_ptr<PricingEngine> engine2(
          new AnalyticDiscreteGeometricAveragePriceAsianEngine(stochProcess));
    option.setPricingEngine(engine2);
    Real expected = option.NPV();

    if (std::fabs(calculated-expected) > tolerance) {
        REPORT_FAILURE("value", averageType, runningAccumulator, pastFixings,
                       fixingDates, payoff, exercise, spot->value(),
                       qRate->value(), rRate->value(), today,
                       vol->value(), expected, calculated, tolerance);
    }
}

void testDiscreteGeometricAveragePriceHeston(const ext::shared_ptr<PricingEngine>& engine,
                                             const Real tol[]) {

    // data from "A Recursive Method for Discretely Monitored Geometric Asian Option
    // Prices", Kim, Kim, Kim & Wee, Bull. Korean Math. Soc. 53, 733-749, 2016
    int days[] = {
        30, 91, 182, 365, 730, 1095,
        30, 91, 182, 365, 730, 1095,
        30, 91, 182, 365, 730, 1095
    };
    Real strikes[] = {
        90, 90, 90, 90, 90, 90,
        100, 100, 100, 100, 100, 100,
        110, 110, 110, 110, 110, 110
    };

    // Prices from Tables 1, 2 and 3
    Real prices[] = {
        10.2732, 10.9554, 11.9916, 13.6950, 16.1773, 18.0146,
        2.4389, 3.7881, 5.2132, 7.2243, 9.9948, 12.0639,
        0.1012, 0.5949, 1.4444, 2.9479, 5.3531, 7.3315
    };

    DayCounter dc = Actual365Fixed();
    Date today = Settings::instance().evaluationDate();

    Handle<Quote> spot(ext::shared_ptr<Quote>(new SimpleQuote(100)));
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    auto rRate = ext::make_shared<SimpleQuote>(0.05);

    Real v0 = 0.09;

    Option::Type type(Option::Call);
    Average::Type averageType = Average::Geometric;

    Real runningAccumulator = 1.0;
    Size pastFixings = 0;

    for (Size i=0; i<std::size(strikes); i++) {
        Real strike = strikes[i];
        int day = days[i];
        Real expected = prices[i];
        Real tolerance = tol[i];

        Size futureFixings = int(std::floor(day/7.0));
        std::vector<Date> fixingDates(futureFixings);

        Date expiryDate = today + day*Days;

        // I suppose "weekly fixings" roughly means this?
        for (int i=futureFixings-1; i>=0; i--) {
            fixingDates[i] = expiryDate - i * 7;
        }

        ext::shared_ptr<Exercise> europeanExercise(new EuropeanExercise(expiryDate));
        ext::shared_ptr<StrikedTypePayoff> payoff(new PlainVanillaPayoff(type, strike));

        DiscreteAveragingAsianOption option(averageType, runningAccumulator, pastFixings,
                                            fixingDates, payoff, europeanExercise);
        option.setPricingEngine(engine);

        Real calculated = option.NPV();

        if (std::fabs(calculated-expected) > tolerance) {
            REPORT_FAILURE("value", averageType, 1.0, 0.0,
                       std::vector<Date>(), payoff, europeanExercise, spot->value(),
                       qRate->value(), rRate->value(), today,
                       std::sqrt(v0), expected, calculated, tolerance);
        }
    }
}

BOOST_AUTO_TEST_CASE(testMCDiscreteGeometricAveragePriceHeston) {

    BOOST_TEST_MESSAGE("Testing MC discrete geometric average-price Asians under Heston...");

    // 30-day options need wider tolerance due to uncertainty around what "weekly
    // fixing" dates mean over a 30-day month!
    Real tol[] = {
        4.0e-2, 2.0e-2, 2.0e-2, 4.0e-2, 8.0e-2, 2.0e-1,
        1.0e-1, 4.0e-2, 3.0e-2, 2.0e-2, 9.0e-2, 2.0e-1,
        2.0e-2, 1.0e-2, 2.0e-2, 2.0e-2, 7.0e-2, 2.0e-1
    };

    DayCounter dc = Actual365Fixed();
    Date today = Settings::instance().evaluationDate();

    Handle<Quote> spot(ext::shared_ptr<Quote>(new SimpleQuote(100)));
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.05);
    auto rTS = flatRate(today, rRate, dc);

    Real v0 = 0.09;
    Real kappa = 1.15;
    Real theta = 0.0348;
    Real sigma = 0.39;
    Real rho = -0.64;

    ext::shared_ptr<HestonProcess> hestonProcess(new
        HestonProcess(Handle<YieldTermStructure>(rTS), Handle<YieldTermStructure>(qTS),
            spot, v0, kappa, theta, sigma, rho));

    ext::shared_ptr<PricingEngine> engine =
        MakeMCDiscreteGeometricAPHestonEngine<LowDiscrepancy>(hestonProcess)
        .withSamples(8191)
        .withSeed(43);

    testDiscreteGeometricAveragePriceHeston(engine, tol);
}

BOOST_AUTO_TEST_CASE(testMCDiscreteArithmeticAveragePrice) {

    BOOST_TEST_MESSAGE(
           "Testing Monte Carlo discrete arithmetic average-price Asians...");

    // data from "Asian Option", Levy, 1997
    // in "Exotic Options: The State of the Art",
    // edited by Clewlow, Strickland
    DiscreteAverageData cases4[] = {
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 2,
          0.13, true, 1.3942835683 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 4,
          0.13, true, 1.5852442983 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 8,
          0.13, true, 1.66970673 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 12,
          0.13, true, 1.6980019214 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 26,
          0.13, true, 1.7255070456 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 52,
          0.13, true, 1.7401553533 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 100,
          0.13, true, 1.7478303712 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 250,
          0.13, true, 1.7490291943 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 500,
          0.13, true, 1.7515113291 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 1000,
          0.13, true, 1.7537344885 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 2,
          0.13, true, 1.8496053697 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 4,
          0.13, true, 2.0111495205 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 8,
          0.13, true, 2.0852138818 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 12,
          0.13, true, 2.1105094397 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 26,
          0.13, true, 2.1346526695 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 52,
          0.13, true, 2.147489651 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 100,
          0.13, true, 2.154728109 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 250,
          0.13, true, 2.1564276565 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 500,
          0.13, true, 2.1594238588 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 1000,
          0.13, true, 2.1595367326 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 2,
          0.13, true, 2.63315092584 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 4,
          0.13, true, 2.76723962361 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 8,
          0.13, true, 2.83124836881 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 12,
          0.13, true, 2.84290301412 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 26,
          0.13, true, 2.88179560417 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 52,
          0.13, true, 2.88447044543 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 100,
          0.13, true, 2.89985329603 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 250,
          0.13, true, 2.90047296063 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 500,
          0.13, true, 2.89813412160 },
        { Option::Put, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 1000,
          0.13, true, 2.89703362437 }
   };

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.03);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.06);
    auto rTS = flatRate(today, rRate, dc);
    auto vol = ext::make_shared<SimpleQuote>(0.20);
    auto volTS = flatVol(today, vol, dc);

    const auto stochProcess
        = ext::make_shared<BlackScholesMertonProcess>(
            Handle<Quote>(spot),
            Handle<YieldTermStructure>(qTS),
            Handle<YieldTermStructure>(rTS),
            Handle<BlackVolTermStructure>(volTS)
        );

    const ext::shared_ptr<PricingEngine> fdEngine
        = ext::make_shared<FdBlackScholesAsianEngine>(stochProcess, 100, 100, 100);

    const ext::shared_ptr<PricingEngine> twEngine
        = ext::make_shared<TurnbullWakemanAsianEngine>(stochProcess);

    const ext::shared_ptr<PricingEngine> choiEngine
        = ext::make_shared<ChoiAsianEngine>(stochProcess, 10, 2 << 12);


    Average::Type averageType = Average::Arithmetic;
    Real runningSum = 0.0;
    Size pastFixings = 0;
    for (auto& l : cases4) {
        ext::shared_ptr<StrikedTypePayoff> payoff(new PlainVanillaPayoff(l.type, l.strike));

        Time dt = l.length / (l.fixings - 1);
        std::vector<Time> timeIncrements(l.fixings);
        std::vector<Date> fixingDates(l.fixings);
        timeIncrements[0] = l.first;
        fixingDates[0] = today + timeToDays(timeIncrements[0]);
        for (Size i = 1; i < l.fixings; i++) {
            timeIncrements[i] = i * dt + l.first;
            fixingDates[i] = today + timeToDays(timeIncrements[i]);
        }
        ext::shared_ptr<Exercise> exercise(new EuropeanExercise(fixingDates[l.fixings - 1]));

        spot->setValue(l.underlying);
        qRate->setValue(l.dividendYield);
        rRate->setValue(l.riskFreeRate);
        vol->setValue(l.volatility);

        const ext::shared_ptr<PricingEngine> engine =
            MakeMCDiscreteArithmeticAPEngine<LowDiscrepancy>(stochProcess)
                .withSamples(2047)
                .withControlVariate(l.controlVariate);

        DiscreteAveragingAsianOption option(averageType, runningSum,
                                            pastFixings, fixingDates,
                                            payoff, exercise);
        option.setPricingEngine(engine);

        Real calculated = option.NPV();
        Real expected = l.result;
        Real tolerance = 2.0e-2;
        if (std::fabs(calculated-expected) > tolerance) {
            REPORT_FAILURE("value", averageType, runningSum, pastFixings,
                        fixingDates, payoff, exercise, spot->value(),
                        qRate->value(), rRate->value(), today,
                        vol->value(), expected, calculated, tolerance);
        }

        if (l.fixings < 100) {
            option.setPricingEngine(fdEngine);
            calculated = option.NPV();
            if (std::fabs(calculated-expected) > tolerance) {
                BOOST_TEST_MESSAGE(
                    "The consistency check of the PDE engine failed");
                REPORT_FAILURE("value", averageType, runningSum, pastFixings,
                            fixingDates, payoff, exercise, spot->value(),
                            qRate->value(), rRate->value(), today,
                            vol->value(), expected, calculated, tolerance);
            }
        }

        option.setPricingEngine(twEngine);
        calculated = option.NPV();
        tolerance = 3.0e-2;
        if (std::fabs(calculated - expected) > tolerance) {
            BOOST_TEST_MESSAGE(
                "The consistency check of the analytic approximation engine failed");
            REPORT_FAILURE("value", averageType, runningSum, pastFixings, fixingDates, payoff,
                           exercise, spot->value(), qRate->value(), rRate->value(), today,
                           vol->value(), expected, calculated, tolerance);
        }

        if (l.fixings < 100) {
            option.setPricingEngine(choiEngine);
            calculated = option.NPV();
            if (std::fabs(calculated-expected) > tolerance) {
                BOOST_TEST_MESSAGE(
                    "The consistency check of the Choi Asian engine failed");
                REPORT_FAILURE("value", averageType, runningSum, pastFixings,
                            fixingDates, payoff, exercise, spot->value(),
                            qRate->value(), rRate->value(), today,
                            vol->value(), expected, calculated, tolerance);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testMCDiscreteArithmeticAveragePriceHeston) {

    BOOST_TEST_MESSAGE(
           "Testing Monte Carlo discrete arithmetic average-price Asians in Heston model...");

    // data from "A numerical method to price exotic path-dependent
    // options on an underlying described by the Heston stochastic
    // volatility model", Ballestra, Pacelli and Zirilli, Journal
    // of Banking & Finance, 2007 (section 4 - Numerical Results)

    // nb. for Heston, the volatility param below is ignored
    DiscreteAverageData cases[] = {
        { Option::Call, 120.0, 100.0, 0.0, 0.05, 1.0/12.0, 11.0/12.0, 12,
          0.1, false, 22.50 }
    };

    Real vol = 0.3;
    Real v0 = vol*vol;
    Real kappa = 11.35;
    Real theta = 0.022;
    Real sigma = 0.618;
    Real rho = -0.5;

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.03);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.06);
    auto rTS = flatRate(today, rRate, dc);

    Average::Type averageType = Average::Arithmetic;
    Real runningSum = 0.0;
    Size pastFixings = 0;

    for (auto& l : cases) {

        ext::shared_ptr<StrikedTypePayoff> payoff(new PlainVanillaPayoff(l.type, l.strike));

        Time dt = l.length / (l.fixings - 1);
        std::vector<Time> timeIncrements(l.fixings);
        std::vector<Date> fixingDates(l.fixings);
        timeIncrements[0] = l.first;
        fixingDates[0] = today + Integer(timeIncrements[0]*365.25);
        for (Size i = 1; i < l.fixings; i++) {
            timeIncrements[i] = i * dt + l.first;
            fixingDates[i] = today + Integer(timeIncrements[i]*365.25);
        }
        ext::shared_ptr<Exercise> exercise(new EuropeanExercise(fixingDates[l.fixings - 1]));

        spot->setValue(l.underlying);
        qRate->setValue(l.dividendYield);
        rRate->setValue(l.riskFreeRate);

        ext::shared_ptr<HestonProcess> hestonProcess(new
            HestonProcess(Handle<YieldTermStructure>(rTS),
            Handle<YieldTermStructure>(qTS),
            Handle<Quote>(spot),
            v0, kappa, theta, sigma, rho));

        ext::shared_ptr<PricingEngine> engine =
            MakeMCDiscreteArithmeticAPHestonEngine<LowDiscrepancy>(hestonProcess)
                .withSeed(42)
                .withSamples(4095);

        DiscreteAveragingAsianOption option(averageType, runningSum,
                                            pastFixings, fixingDates,
                                            payoff, exercise);
        option.setPricingEngine(engine);

        Real calculated = option.NPV();
        Real expected = l.result;
        // Bounds given in paper, "22.48 to 22.52"
        Real tolerance = 5.0e-2;

        if (std::fabs(calculated-expected) > tolerance) {
            REPORT_FAILURE("value", averageType, runningSum, pastFixings,
                        fixingDates, payoff, exercise, spot->value(),
                        qRate->value(), rRate->value(), today,
                        vol, expected, calculated, tolerance);
        }

        // Also test the control variate version of the pricer
        ext::shared_ptr<PricingEngine> engine2 =
            MakeMCDiscreteArithmeticAPHestonEngine<LowDiscrepancy>(hestonProcess)
                .withSeed(42)
                .withSteps(48)
                .withSamples(4095)
                .withControlVariate(true);

        option.setPricingEngine(engine2);

        Real calculatedCV = option.NPV();
        Real expectedCV = l.result;
        tolerance = 3.0e-2;

        if (std::fabs(calculatedCV-expectedCV) > tolerance) {
            REPORT_FAILURE("value", averageType, runningSum, pastFixings,
                        fixingDates, payoff, exercise, spot->value(),
                        qRate->value(), rRate->value(), today,
                        vol, expectedCV, calculatedCV, tolerance);
        }
    }

    // An additional dataset using the Heston parameters coming from "General lower 
    // bounds for arithmetic Asian option prices", Applied Mathematical Finance 15(2)
    // 123-149 (2008), by Albrecher, H., Mayer, P., and Schoutens, W. The numerical
    // accuracy of prices given in Table 6 is low, but higher accuracy prices for the
    // same parameters and options are reported by in "Pricing bounds and approximations
    // for discrete arithmetic Asian options under time-changed Levy processes" by Zeng,
    // P.P., and Kwok Y.K. (2013) in Table 4.
    Real strikes[] = {60.0, 80.0, 100.0, 120.0, 140.0};
    Real prices[] = {42.5990, 29.3698, 18.2360, 10.0565, 4.9609};

    Real v02 = 0.0175;
    Real kappa2 = 1.5768;
    Real theta2 = 0.0398;
    Real sigma2 = 0.5751;
    Real rho2 = -0.5711;

    DayCounter dc2 = Actual365Fixed();

    auto spot2 = ext::make_shared<SimpleQuote>(100.0);
    auto qRate2 = ext::make_shared<SimpleQuote>(0.0);
    auto qTS2 = flatRate(today, qRate2, dc2);
    auto rRate2 = ext::make_shared<SimpleQuote>(0.03);
    auto rTS2 = flatRate(today, rRate2, dc2);

    ext::shared_ptr<HestonProcess> hestonProcess2(new
        HestonProcess(Handle<YieldTermStructure>(rTS2),
        Handle<YieldTermStructure>(qTS2),
        Handle<Quote>(spot2),
        v02, kappa2, theta2, sigma2, rho2));

    ext::shared_ptr<PricingEngine> engine3 =
        MakeMCDiscreteArithmeticAPHestonEngine<LowDiscrepancy>(hestonProcess2)
            .withSeed(42)
            .withSteps(180)
            .withSamples(8191);

    ext::shared_ptr<PricingEngine> engine4 =
        MakeMCDiscreteArithmeticAPHestonEngine<LowDiscrepancy>(hestonProcess2)
            .withSeed(42)
            .withSteps(180)
            .withSamples(8191)
            .withControlVariate(true);

    std::vector<Date> fixingDates(120);
    for (Size i=1; i<=120; i++) {
        fixingDates[i-1] = today + Period(i, Months);
    }

    ext::shared_ptr<Exercise> exercise(new
        EuropeanExercise(fixingDates[119]));

    for (Size i=0; i<std::size(prices); i++) {
        Real strike = strikes[i];
        Real expected = prices[i];

        ext::shared_ptr<StrikedTypePayoff> payoff(new
            PlainVanillaPayoff(Option::Call, strike));

        DiscreteAveragingAsianOption option(averageType, runningSum,
                                            pastFixings, fixingDates,
                                            payoff, exercise);

        option.setPricingEngine(engine3);
        Real calculated = option.NPV();
        Real tolerance = 9.0e-2;

        if (std::fabs(calculated-expected) > tolerance) {
            REPORT_FAILURE("value", averageType, runningSum, pastFixings,
                        fixingDates, payoff, exercise, spot->value(),
                        qRate2->value(), rRate2->value(), today,
                        vol, expected, calculated, tolerance);
        }

        option.setPricingEngine(engine4);
        calculated = option.NPV();
        tolerance = 3.0e-2;

        if (std::fabs(calculated-expected) > tolerance) {
            REPORT_FAILURE("value", averageType, runningSum, pastFixings,
                        fixingDates, payoff, exercise, spot->value(),
                        qRate2->value(), rRate2->value(), today,
                        vol, expected, calculated, tolerance);
        }
    }
}


BOOST_AUTO_TEST_CASE(testMCDiscreteArithmeticAverageStrike) {

    BOOST_TEST_MESSAGE(
          "Testing Monte Carlo discrete arithmetic average-strike Asians...");

    // data from "Asian Option", Levy, 1997
    // in "Exotic Options: The State of the Art",
    // edited by Clewlow, Strickland
    DiscreteAverageData cases5[] = {
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 2,
          0.13, true, 1.51917595129 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 4,
          0.13, true, 1.67940165674 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 8,
          0.13, true, 1.75371215251 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 12,
          0.13, true, 1.77595318693 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 26,
          0.13, true, 1.81430536630 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 52,
          0.13, true, 1.82269246898 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 100,
          0.13, true, 1.83822402464 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 250,
          0.13, true, 1.83875059026 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 500,
          0.13, true, 1.83750703638 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 0.0, 11.0/12.0, 1000,
          0.13, true, 1.83887181884 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 2,
          0.13, true, 1.51154400089 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 4,
          0.13, true, 1.67103508506 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 8,
          0.13, true, 1.74529684070 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 12,
          0.13, true, 1.76667074564 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 26,
          0.13, true, 1.80528400613 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 52,
          0.13, true, 1.81400883891 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 100,
          0.13, true, 1.82922901451 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 250,
          0.13, true, 1.82937111773 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 500,
          0.13, true, 1.82826193186 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 1.0/12.0, 11.0/12.0, 1000,
          0.13, true, 1.82967846654 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 2,
          0.13, true, 1.49648170891 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 4,
          0.13, true, 1.65443100462 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 8,
          0.13, true, 1.72817806731 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 12,
          0.13, true, 1.74877367895 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 26,
          0.13, true, 1.78733801988 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 52,
          0.13, true, 1.79624826757 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 100,
          0.13, true, 1.81114186876 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 250,
          0.13, true, 1.81101152587 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 500,
          0.13, true, 1.81002311939 },
        { Option::Call, 90.0, 87.0, 0.06, 0.025, 3.0/12.0, 11.0/12.0, 1000,
          0.13, true, 1.81145760308 }
    };

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.03);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.06);
    auto rTS = flatRate(today, rRate, dc);
    auto vol = ext::make_shared<SimpleQuote>(0.20);
    auto volTS = flatVol(today, vol, dc);

    Average::Type averageType = Average::Arithmetic;
    Real runningSum = 0.0;
    Size pastFixings = 0;
    for (auto& l : cases5) {

        ext::shared_ptr<StrikedTypePayoff> payoff(new PlainVanillaPayoff(l.type, l.strike));

        Time dt = l.length / (l.fixings - 1);
        std::vector<Time> timeIncrements(l.fixings);
        std::vector<Date> fixingDates(l.fixings);
        timeIncrements[0] = l.first;
        fixingDates[0] = today + timeToDays(timeIncrements[0]);
        for (Size i = 1; i < l.fixings; i++) {
            timeIncrements[i] = i * dt + l.first;
            fixingDates[i] = today + timeToDays(timeIncrements[i]);
        }
        ext::shared_ptr<Exercise> exercise(new EuropeanExercise(fixingDates[l.fixings - 1]));

        spot->setValue(l.underlying);
        qRate->setValue(l.dividendYield);
        rRate->setValue(l.riskFreeRate);
        vol->setValue(l.volatility);

        ext::shared_ptr<BlackScholesMertonProcess> stochProcess(new
            BlackScholesMertonProcess(Handle<Quote>(spot),
                                      Handle<YieldTermStructure>(qTS),
                                      Handle<YieldTermStructure>(rTS),
                                      Handle<BlackVolTermStructure>(volTS)));

        ext::shared_ptr<PricingEngine> engine =
            MakeMCDiscreteArithmeticASEngine<LowDiscrepancy>(stochProcess)
            .withSeed(3456789)
            .withSamples(1023);

        DiscreteAveragingAsianOption option(averageType, runningSum,
                                            pastFixings, fixingDates,
                                            payoff, exercise);
        option.setPricingEngine(engine);

        Real calculated = option.NPV();
        Real expected = l.result;
        Real tolerance = 2.0e-2;
        if (std::fabs(calculated-expected) > tolerance) {
            REPORT_FAILURE("value", averageType, runningSum, pastFixings,
                           fixingDates, payoff, exercise, spot->value(),
                           qRate->value(), rRate->value(), today,
                           vol->value(), expected, calculated, tolerance);
        }
    }
}

BOOST_AUTO_TEST_CASE(testMCDiscreteArithmeticAverageStrikeExerciseDate) {

    BOOST_TEST_MESSAGE(
          "Testing that MC arithmetic average-strike Asian is sensitive to exercise date...");

    // Issue #646: the engine was insensitive to exercise date because
    // timeGrid() did not include it.

    Date today = Date::todaysDate();
    DayCounter dc = Actual360();

    auto spot = ext::make_shared<SimpleQuote>(90.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    auto rRate = ext::make_shared<SimpleQuote>(0.0);
    auto vol = ext::make_shared<SimpleQuote>(0.20);

    auto qTS = flatRate(today, qRate, dc);
    auto rTS = flatRate(today, rRate, dc);
    auto volTS = flatVol(today, vol, dc);

    auto stochProcess = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spot),
        Handle<YieldTermStructure>(qTS),
        Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(volTS));

    auto payoff = ext::make_shared<PlainVanillaPayoff>(Option::Call, 90.0);
    Average::Type averageType = Average::Arithmetic;
    Real runningSum = 0.0;
    Size pastFixings = 0;

    // monthly fixings for 6 months
    std::vector<Date> fixingDates;
    for (Size i = 0; i <= 6; i++)
        fixingDates.push_back(today + Period(i, Months));

    // price with exercise at last fixing
    auto exercise1 = ext::make_shared<EuropeanExercise>(fixingDates.back());
    DiscreteAveragingAsianOption option1(
        averageType, runningSum, pastFixings, fixingDates, payoff, exercise1);
    option1.setPricingEngine(
        MakeMCDiscreteArithmeticASEngine<LowDiscrepancy>(stochProcess)
        .withSeed(42).withSamples(8191));
    Real price1 = option1.NPV();

    // price with exercise 3 months after last fixing
    auto exercise2 = ext::make_shared<EuropeanExercise>(
        fixingDates.back() + Period(3, Months));
    DiscreteAveragingAsianOption option2(
        averageType, runningSum, pastFixings, fixingDates, payoff, exercise2);
    option2.setPricingEngine(
        MakeMCDiscreteArithmeticASEngine<LowDiscrepancy>(stochProcess)
        .withSeed(42).withSamples(8191));
    Real price2 = option2.NPV();

    // with r=q=0 and vol>0, a later exercise date must give a higher price
    if (price2 <= price1)
        BOOST_FAIL("average-strike Asian option should be sensitive to "
                   "exercise date: price with exercise at last fixing = "
                   << std::setprecision(16) << std::scientific << price1
                   << ", price with exercise 3 months later = " << price2);

}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAveragePriceGreeks) {

    BOOST_TEST_MESSAGE("Testing discrete-averaging geometric Asian greeks...");

    std::map<std::string,Real> calculated, expected, tolerance;
    tolerance["delta"]  = 1.0e-5;
    tolerance["gamma"]  = 1.0e-5;
    tolerance["theta"]  = 1.0e-5;
    tolerance["rho"]    = 1.0e-5;
    tolerance["divRho"] = 1.0e-5;
    tolerance["vega"]   = 1.0e-5;

    Option::Type types[] = { Option::Call, Option::Put };
    Real underlyings[] = { 100.0 };
    Real strikes[] = { 90.0, 100.0, 110.0 };
    Rate qRates[] = { 0.04, 0.05, 0.06 };
    Rate rRates[] = { 0.01, 0.05, 0.15 };
    Integer lengths[] = { 1, 2 };
    Volatility vols[] = { 0.11, 0.50, 1.20 };

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();
    Settings::instance().evaluationDate() = today;

    auto spot = ext::make_shared<SimpleQuote>(0.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    Handle<YieldTermStructure> qTS(flatRate(qRate, dc));
    auto rRate = ext::make_shared<SimpleQuote>(0.0);
    Handle<YieldTermStructure> rTS(flatRate(rRate, dc));
    auto vol = ext::make_shared<SimpleQuote>(0.0);
    Handle<BlackVolTermStructure> volTS(flatVol(vol, dc));

    ext::shared_ptr<BlackScholesMertonProcess> process(
         new BlackScholesMertonProcess(Handle<Quote>(spot), qTS, rTS, volTS));

    for (auto& type : types) {
        for (Real strike : strikes) {
            for (int length : lengths) {

                ext::shared_ptr<EuropeanExercise> maturity(
                    new EuropeanExercise(today + length * Years));

                auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);

                Real runningAverage = 120;
                Size pastFixings = 1;

                std::vector<Date> fixingDates;
                for (Date d = today + 3 * Months; d <= maturity->lastDate(); d += 3 * Months)
                    fixingDates.push_back(d);


                ext::shared_ptr<PricingEngine> engine(
                    new AnalyticDiscreteGeometricAveragePriceAsianEngine(process));

                DiscreteAveragingAsianOption option(Average::Geometric, runningAverage, pastFixings,
                                                    fixingDates, payoff, maturity);
                option.setPricingEngine(engine);

                for (Real u : underlyings) {
                    for (Real m : qRates) {
                        for (Real n : rRates) {
                            for (Real v : vols) {

                                Rate q = m, r = n;
                                spot->setValue(u);
                                qRate->setValue(q);
                                rRate->setValue(r);
                                vol->setValue(v);

                                Real value = option.NPV();
                                calculated["delta"] = option.delta();
                                calculated["gamma"] = option.gamma();
                                calculated["theta"] = option.theta();
                                calculated["rho"] = option.rho();
                                calculated["divRho"] = option.dividendRho();
                                calculated["vega"] = option.vega();

                                if (value > spot->value() * 1.0e-5) {
                                    // perturb spot and get delta and gamma
                                    Real du = u * 1.0e-4;
                                    spot->setValue(u + du);
                                    Real value_p = option.NPV(), delta_p = option.delta();
                                    spot->setValue(u - du);
                                    Real value_m = option.NPV(), delta_m = option.delta();
                                    spot->setValue(u);
                                    expected["delta"] = (value_p - value_m) / (2 * du);
                                    expected["gamma"] = (delta_p - delta_m) / (2 * du);

                                    // perturb rates and get rho and dividend rho
                                    Spread dr = r * 1.0e-4;
                                    rRate->setValue(r + dr);
                                    value_p = option.NPV();
                                    rRate->setValue(r - dr);
                                    value_m = option.NPV();
                                    rRate->setValue(r);
                                    expected["rho"] = (value_p - value_m) / (2 * dr);

                                    Spread dq = q * 1.0e-4;
                                    qRate->setValue(q + dq);
                                    value_p = option.NPV();
                                    qRate->setValue(q - dq);
                                    value_m = option.NPV();
                                    qRate->setValue(q);
                                    expected["divRho"] = (value_p - value_m) / (2 * dq);

                                    // perturb volatility and get vega
                                    Volatility dv = v * 1.0e-4;
                                    vol->setValue(v + dv);
                                    value_p = option.NPV();
                                    vol->setValue(v - dv);
                                    value_m = option.NPV();
                                    vol->setValue(v);
                                    expected["vega"] = (value_p - value_m) / (2 * dv);

                                    // perturb date and get theta
                                    Time dT = dc.yearFraction(today - 1, today + 1);
                                    Settings::instance().evaluationDate() = today - 1;
                                    value_m = option.NPV();
                                    Settings::instance().evaluationDate() = today + 1;
                                    value_p = option.NPV();
                                    Settings::instance().evaluationDate() = today;
                                    expected["theta"] = (value_p - value_m) / dT;

                                    // compare
                                    std::map<std::string, Real>::iterator it;
                                    for (it = calculated.begin(); it != calculated.end(); ++it) {
                                        std::string greek = it->first;
                                        Real expct = expected[greek], calcl = calculated[greek],
                                             tol = tolerance[greek];
                                        Real error = relativeError(expct, calcl, u);
                                        if (error > tol) {
                                            REPORT_FAILURE(greek, Average::Geometric,
                                                           runningAverage, pastFixings,
                                                           std::vector<Date>(), payoff, maturity, u,
                                                           q, r, today, v, expct, calcl, tol);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testPastFixings) {

    BOOST_TEST_MESSAGE("Testing use of past fixings in Asian options...");

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.03);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.06);
    auto rTS = flatRate(today, rRate, dc);
    auto vol = ext::make_shared<SimpleQuote>(0.20);
    auto volTS = flatVol(today, vol, dc);

    ext::shared_ptr<StrikedTypePayoff> payoff(
                                  new PlainVanillaPayoff(Option::Put, 100.0));


    ext::shared_ptr<Exercise> exercise(new EuropeanExercise(today + 1*Years));

    ext::shared_ptr<BlackScholesMertonProcess> stochProcess(
        new BlackScholesMertonProcess(Handle<Quote>(spot),
                                      Handle<YieldTermStructure>(qTS),
                                      Handle<YieldTermStructure>(rTS),
                                      Handle<BlackVolTermStructure>(volTS)));

    // MC arithmetic average-price

    Real runningSum = 0.0;
    Size pastFixings = 0;
    std::vector<Date> fixingDates1;
    for (Integer i=0; i<=12; ++i)
        fixingDates1.push_back(today + i*Months);

    DiscreteAveragingAsianOption option1(Average::Arithmetic, runningSum,
                                         pastFixings, fixingDates1,
                                         payoff, exercise);

    pastFixings = 2;
    runningSum = pastFixings * spot->value() * 0.8;
    std::vector<Date> fixingDates2;
    for (Integer i=-2; i<=12; ++i)
        fixingDates2.push_back(today + i*Months);

    DiscreteAveragingAsianOption option2(Average::Arithmetic, runningSum,
                                         pastFixings, fixingDates2,
                                         payoff, exercise);

    ext::shared_ptr<PricingEngine> engine =
        MakeMCDiscreteArithmeticAPEngine<LowDiscrepancy>(stochProcess)
        .withSamples(2047);

    option1.setPricingEngine(engine);
    option2.setPricingEngine(engine);

    Real price1 = option1.NPV();
    Real price2 = option2.NPV();

    if (close(price1, price2)) {
        BOOST_ERROR(
             "past fixings had no effect on arithmetic average-price option"
             << "\n  without fixings: " << price1
             << "\n  with fixings:    " << price2);
    }

    // Test past-fixings-as-a-vector interface

    std::vector<Real> allPastFixings = {spot->value() * 0.8, spot->value() * 0.8};

    DiscreteAveragingAsianOption option1a(Average::Arithmetic, fixingDates1,
                                          payoff, exercise);

    DiscreteAveragingAsianOption option2a(Average::Arithmetic, fixingDates2,
                                          payoff, exercise, allPastFixings);

    option1a.setPricingEngine(engine);
    option2a.setPricingEngine(engine);

    Real price1a = option1a.NPV();
    Real price2a = option2a.NPV();

    if (std::fabs(price1 - price1a) > 1e-8) {
        BOOST_ERROR(
             "Unseasoned option prices do not match in old and new interface"
             << "\n  Old Interface: " << price1
             << "\n  New Interface: " << price1a);
    }

    if (std::fabs(price2 - price2a) > 1e-8) {
        BOOST_ERROR(
             "Seasoned option prices do not match in old and new interface"
             << "\n  Old Interface: " << price2
             << "\n  New Interface: " << price2a);
    }

    // MC arithmetic average-strike

    engine =
        MakeMCDiscreteArithmeticASEngine<LowDiscrepancy>(stochProcess)
        .withSamples(2047);

    option1.setPricingEngine(engine);
    option2.setPricingEngine(engine);

    price1 = option1.NPV();
    price2 = option2.NPV();

    if (close(price1, price2)) {
        BOOST_ERROR(
             "past fixings had no effect on arithmetic average-strike option"
             << "\n  without fixings: " << price1
             << "\n  with fixings:    " << price2);
    }

    // analytic geometric average-price

    Real runningProduct = 1.0;
    pastFixings = 0;

    DiscreteAveragingAsianOption option3(Average::Geometric, runningProduct,
                                         pastFixings, fixingDates1,
                                         payoff, exercise);

    pastFixings = 2;
    runningProduct = spot->value() * spot->value();

    DiscreteAveragingAsianOption option4(Average::Geometric, runningProduct,
                                         pastFixings, fixingDates2,
                                         payoff, exercise);

    engine = ext::shared_ptr<PricingEngine>(
          new AnalyticDiscreteGeometricAveragePriceAsianEngine(stochProcess));

    option3.setPricingEngine(engine);
    option4.setPricingEngine(engine);

    Real price3 = option3.NPV();
    Real price4 = option4.NPV();

    if (close(price3, price4)) {
        BOOST_ERROR(
             "past fixings had no effect on geometric average-price option"
             << "\n  without fixings: " << price3
             << "\n  with fixings:    " << price4);
    }

    // MC geometric average-price

    engine =
        MakeMCDiscreteGeometricAPEngine<LowDiscrepancy>(stochProcess)
        .withSamples(2047);

    option3.setPricingEngine(engine);
    option4.setPricingEngine(engine);

    price3 = option3.NPV();
    price4 = option4.NPV();

    if (close(price3, price4)) {
        BOOST_ERROR(
             "past fixings had no effect on geometric average-price option"
             << "\n  without fixings: " << price3
             << "\n  with fixings:    " << price4);
    }

}

BOOST_AUTO_TEST_CASE(testPastFixingsModelDependency) {

    BOOST_TEST_MESSAGE(
        "Testing use of past fixings in Asian options where model dependency is flagged...");

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.03);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.06);
    auto rTS = flatRate(today, rRate, dc);
    auto vol = ext::make_shared<SimpleQuote>(0.20);
    auto volTS = flatVol(today, vol, dc);

    ext::shared_ptr<StrikedTypePayoff> call_payoff(new PlainVanillaPayoff(Option::Call, 20.0));
    ext::shared_ptr<StrikedTypePayoff> put_payoff(new PlainVanillaPayoff(Option::Put, 20.0));

    std::vector<Date> fixingDates = {today - 6 * Weeks, today - 2 * Weeks, today + 2 * Weeks,
                                     today + 6 * Weeks};

    ext::shared_ptr<Exercise> exercise(new EuropeanExercise(today + 6 * Weeks));

    ext::shared_ptr<BlackScholesMertonProcess> stochProcess(new BlackScholesMertonProcess(
        Handle<Quote>(spot), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(volTS)));

    // Test guaranteed exercise (calls) and permanent OTMness (puts), with the average price TW
    // engine

    ext::shared_ptr<PricingEngine> engine = ext::shared_ptr<PricingEngine>(
        new TurnbullWakemanAsianEngine(stochProcess));

    std::vector<Real> allPastFixings = {spot->value(), spot->value()};

    DiscreteAveragingAsianOption call_option(Average::Arithmetic, fixingDates, call_payoff,
                                             exercise, allPastFixings);
    DiscreteAveragingAsianOption put_option(Average::Arithmetic, fixingDates, put_payoff, exercise,
                                            allPastFixings);

    call_option.setPricingEngine(engine);
    put_option.setPricingEngine(engine);

    // The expected call NPV is equal to that of an averaging forward over the same fixing dates,
    // since exercise is guaranteed
    Real expected_call_option_npv =
        rTS->discount(exercise->lastDate()) *
        ((100.0 + 100.0 + 100.0 * qTS->discount(fixingDates[2]) / rTS->discount(fixingDates[2]) +
          100.0 * qTS->discount(fixingDates[3]) / rTS->discount(fixingDates[3])) /
             fixingDates.size() -
         call_payoff->strike());

    BOOST_CHECK_EQUAL(call_option.NPV(), expected_call_option_npv);
    BOOST_CHECK_EQUAL(put_option.NPV(), 0.0);

    // Compare greeks to numerical greeks
    Real dS = 0.001;
    Real callPrice = call_option.NPV();
    Real putPrice = put_option.NPV();
    Real callDelta = call_option.delta();
    Real callGamma = call_option.gamma();
    Real putDelta = put_option.delta();
    Real putGamma = put_option.gamma();

    auto spotUp = ext::make_shared<SimpleQuote>(100.0+dS);
    auto spotDown = ext::make_shared<SimpleQuote>(100.0-dS);

    ext::shared_ptr<BlackScholesMertonProcess> stochProcessUp(new BlackScholesMertonProcess(
        Handle<Quote>(spotUp), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(volTS)));

    ext::shared_ptr<BlackScholesMertonProcess> stochProcessDown(new BlackScholesMertonProcess(
        Handle<Quote>(spotDown), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(volTS)));

    ext::shared_ptr<PricingEngine> engineUp(
        new TurnbullWakemanAsianEngine(stochProcessUp));

    ext::shared_ptr<PricingEngine> engineDown(
        new TurnbullWakemanAsianEngine(stochProcessDown));

    call_option.setPricingEngine(engineUp);
    Real callCalculatedUp = call_option.NPV();
    put_option.setPricingEngine(engineUp);
    Real putCalculatedUp = put_option.NPV();

    call_option.setPricingEngine(engineDown);
    Real callCalculatedDown = call_option.NPV();
    put_option.setPricingEngine(engineDown);
    Real putCalculatedDown = put_option.NPV();

    Real callDeltaBump = (callCalculatedUp - callCalculatedDown) / (2 * dS);
    Real callGammaBump = (callCalculatedUp + callCalculatedDown - 2*callPrice) / (dS * dS);

    Real putDeltaBump = (putCalculatedUp - putCalculatedDown) / (2 * dS);
    Real putGammaBump = (putCalculatedUp + putCalculatedDown - 2*putPrice) / (dS * dS);

    Real tolerance = 1.0e-8;
    if (std::fabs(callDeltaBump - callDelta) > tolerance) {
        BOOST_ERROR(
            "Seasoned analytic call delta did not match numerical delta:"
            << "\n    analytic delta:  " << callDelta << "\n    bump delta:      " << callDeltaBump
            << "\n    error:           " << std::fabs(callDeltaBump - callDelta));
    }
    if (std::fabs(callGammaBump - callGamma) > tolerance) {
        BOOST_ERROR(
            "Seasoned analytic call gamma did not match numerical gamma:"
            << "\n    analytic gamma:  " << callGamma << "\n    bump gamma:      " << callGammaBump
            << "\n    error:           " << std::fabs(callGammaBump - callGamma));
    }
    if (std::fabs(putDeltaBump - putDelta) > tolerance) {
        BOOST_ERROR(
            "Seasoned analytic put delta did not match numerical delta:"
            << "\n    analytic delta:  " << putDelta << "\n    bump delta:      " << putDeltaBump
            << "\n    error:           " << std::fabs(putDeltaBump - putDelta));
    }
    if (std::fabs(putGammaBump - putGamma) > tolerance) {
        BOOST_ERROR(
            "Seasoned analytic put gamma did not match numerical gamma:"
            << "\n    analytic gamma:  " << putGamma << "\n    bump gamma:      " << putGammaBump
            << "\n    error:           " << std::fabs(putGammaBump - putGamma));
    }
}

BOOST_AUTO_TEST_CASE(testAllFixingsInThePast) {

    BOOST_TEST_MESSAGE(
        "Testing Asian options with all fixing dates in the past...");

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.005);
    auto qTS = flatRate(qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.01);
    auto rTS = flatRate(rRate, dc);
    auto vol = ext::make_shared<SimpleQuote>(0.20);
    auto volTS = flatVol(vol, dc);

    ext::shared_ptr<BlackScholesMertonProcess> stochProcess(
        new BlackScholesMertonProcess(Handle<Quote>(spot),
                                      Handle<YieldTermStructure>(qTS),
                                      Handle<YieldTermStructure>(rTS),
                                      Handle<BlackVolTermStructure>(volTS)));

    Date exerciseDate = today + 2*Weeks;
    Date startDate = exerciseDate - 1*Years;
    std::vector<Date> fixingDates;
    fixingDates.reserve(12);
    for (Integer i = 0; i < 12; ++i)
        fixingDates.push_back(startDate + i*Months);
    Size pastFixings = 12;

    ext::shared_ptr<StrikedTypePayoff> payoff(
                                  new PlainVanillaPayoff(Option::Put, 100.0));
    ext::shared_ptr<Exercise> exercise(new EuropeanExercise(exerciseDate));

    // MC arithmetic average-price

    Real runningSum = pastFixings * spot->value();

    DiscreteAveragingAsianOption option1(Average::Arithmetic, runningSum,
                                         pastFixings, fixingDates,
                                         payoff, exercise);
    option1.setPricingEngine(
        MakeMCDiscreteArithmeticAPEngine<LowDiscrepancy>(stochProcess)
        .withSamples(2047));

    // MC arithmetic average-strike

    DiscreteAveragingAsianOption option2(Average::Arithmetic, runningSum,
                                         pastFixings, fixingDates,
                                         payoff, exercise);
    option2.setPricingEngine(
        MakeMCDiscreteArithmeticASEngine<LowDiscrepancy>(stochProcess)
        .withSamples(2047));

    // MC geometric average-price

    Real runningProduct = std::pow(spot->value(), int(pastFixings));

    DiscreteAveragingAsianOption option3(Average::Geometric, runningProduct,
                                         pastFixings, fixingDates,
                                         payoff, exercise);
    option3.setPricingEngine(
        MakeMCDiscreteGeometricAPEngine<LowDiscrepancy>(stochProcess)
        .withSamples(2047));

    DiscreteAveragingAsianOption option4(Average::Arithmetic, runningSum,
                                         pastFixings, fixingDates,
                                         payoff, exercise);
    option4.setPricingEngine(ext::make_shared<ChoiAsianEngine>(stochProcess));

    // Check that NPV raises a specific exception instead of crashing.
    // (It used to do that.)

    bool raised = false;
    try {
        option1.NPV();
    } catch (detail::PastFixingsOnly&) {
        raised = true;
    }
    if (!raised) {
        BOOST_FAIL("exception expected");
    }

    raised = false;
    try {
        option2.NPV();
    } catch (detail::PastFixingsOnly&) {
        raised = true;
    }
    if (!raised) {
        BOOST_FAIL("exception expected");
    }

    raised = false;
    try {
        option3.NPV();
    } catch (detail::PastFixingsOnly&) {
        raised = true;
    }
    if (!raised) {
        BOOST_FAIL("exception expected");
    }

    raised = false;
    try {
        option4.NPV();
    } catch (Error&) {
        raised = true;
    }
    if (!raised) {
        BOOST_FAIL("exception expected");
    }

    // also check with the evaluation date on last fixing

    Settings::instance().evaluationDate() = fixingDates.back();

    raised = false;
    try {
        option1.NPV();
    } catch (detail::PastFixingsOnly&) {
        raised = true;
    }
    if (!raised) {
        BOOST_FAIL("exception expected");
    }

    raised = false;
    try {
        option2.NPV();
    } catch (detail::PastFixingsOnly&) {
        raised = true;
    }
    if (!raised) {
        BOOST_FAIL("exception expected");
    }

    raised = false;
    try {
        option3.NPV();
    } catch (detail::PastFixingsOnly&) {
        raised = true;
    }
    if (!raised) {
        BOOST_FAIL("exception expected");
    }

    raised = false;
    try {
        option4.NPV();
    } catch (Error&) {
        raised = true;
    }
    if (!raised) {
        BOOST_FAIL("exception expected");
    }
}

BOOST_AUTO_TEST_CASE(testFdArithmeticAsianCoincidingFixings) {

    BOOST_TEST_MESSAGE("Testing finite-difference arithmetic Asian options "
                       "with coinciding fixing times...");

    Date today = Settings::instance().evaluationDate();
    Real spot = 100.0, strike = 101.0;

    struct TestCase {
        DayCounter dayCounter;
        Size pastFixings;
        std::vector<Date> fixingDates;
    };

    // All the remaining fixings have the same time as the exercise date.
    Date maturity = today + 270;
    std::vector<TestCase> cases;
    for (const auto& [pastFixings, remainingFixings] :
         std::vector<std::pair<Size, Size>>{{0, 1}, {0, 2}, {0, 3}, {1, 1}, {3, 1}, {3, 2}})
        cases.push_back(
            {Actual360(), pastFixings, std::vector<Date>(remainingFixings, maturity)});

    // Different dates can also have the same time, depending on the day counter.
    Date july30(30, July, today.year() + 1), july31(31, July, today.year() + 1);
    for (Size pastFixings : {0, 3})
        cases.push_back({Thirty360(Thirty360::European), pastFixings, {july30, july31}});

    for (const auto& testCase : cases) {
        const DayCounter& dc = testCase.dayCounter;
        auto process = ext::make_shared<BlackScholesMertonProcess>(
            Handle<Quote>(ext::make_shared<SimpleQuote>(spot)),
            Handle<YieldTermStructure>(flatRate(today, 0.03, dc)),
            Handle<YieldTermStructure>(flatRate(today, 0.06, dc)),
            Handle<BlackVolTermStructure>(flatVol(today, 0.20, dc)));
        auto asianEngine = ext::make_shared<FdBlackScholesAsianEngine>(process, 50, 100, 200);
        auto europeanEngine = ext::make_shared<AnalyticEuropeanEngine>(process);
        auto exercise = ext::make_shared<EuropeanExercise>(testCase.fixingDates.back());

        // The average is (A + m*S)/(n + m), where A is the sum of the n past fixings and m is
        // the number of remaining ones; the option is thus equivalent to m/(n + m) European
        // options with an adjusted strike.
        Size n = testCase.pastFixings, m = testCase.fixingDates.size();
        Real runningSum = 98.0 * n;
        Real europeanStrike = (strike * (n + m) - runningSum) / m;

        for (Option::Type type : {Option::Call, Option::Put}) {
            BOOST_TEST_CONTEXT("type: " << type << ", day counter: " << dc
                                        << ", past fixings: " << n
                                        << ", remaining fixings: " << m) {
                DiscreteAveragingAsianOption asian(
                    Average::Arithmetic, runningSum, n, testCase.fixingDates,
                    ext::make_shared<PlainVanillaPayoff>(type, strike), exercise);
                asian.setPricingEngine(asianEngine);

                EuropeanOption european(
                    ext::make_shared<PlainVanillaPayoff>(type, europeanStrike), exercise);
                european.setPricingEngine(europeanEngine);

                Real expected = european.NPV() * m / (n + m);
                QL_CHECK_SMALL(asian.NPV() - expected, 1.0e-2);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testTurnbullWakemanAllFixingsInThePast) {

    BOOST_TEST_MESSAGE("Testing Turnbull-Wakeman Asian options with all fixings in the past...");

    Date today = Settings::instance().evaluationDate();
    DayCounter dc = Actual365Fixed();
    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qTS = flatRate(today, 0.01, dc);
    auto rTS = flatRate(today, 0.03, dc);
    auto volTS = flatVol(today, 0.25, dc);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spot), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(volTS));
    auto engine = ext::make_shared<TurnbullWakemanAsianEngine>(process);

    std::vector<Date> fixingDates;
    for (Integer i = 12; i > 0; --i)
        fixingDates.push_back(today - 30 * i);
    std::vector<Real> pastFixings(12, 100.0);
    auto exercise = ext::make_shared<EuropeanExercise>(today + 14);

    for (Option::Type type : {Option::Call, Option::Put}) {
        for (Real strike : {95.0, 100.0, 105.0}) {
            BOOST_TEST_CONTEXT("type: " << type << ", strike: " << strike) {
                auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);
                DiscreteAveragingAsianOption option(Average::Arithmetic, fixingDates, payoff,
                                                   exercise, pastFixings);
                option.setPricingEngine(engine);

                // The fixed average is 100; only discounting to the payment date remains.
                Real expected = (*payoff)(100.0) * rTS->discount(exercise->lastDate());
                QL_CHECK_SMALL(option.NPV() - expected, 1.0e-12);
                BOOST_CHECK_EQUAL(option.delta(), 0.0);
                BOOST_CHECK_EQUAL(option.gamma(), 0.0);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testTurnbullWakemanLastFixingToday) {

    BOOST_TEST_MESSAGE("Testing Turnbull-Wakeman Asian options with the last fixing today...");

    Date today = Settings::instance().evaluationDate();
    DayCounter dc = Actual365Fixed();
    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qTS = flatRate(today, 0.01, dc);
    auto rTS = flatRate(today, 0.03, dc);
    auto volTS = flatVol(today, 0.25, dc);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spot), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(volTS));
    auto engine = ext::make_shared<TurnbullWakemanAsianEngine>(process);

    std::vector<Date> fixingDates;
    for (Integer i = 5; i > 0; --i)
        fixingDates.push_back(today - 30 * i);
    fixingDates.push_back(today);
    std::vector<Real> pastFixings(5, 100.0);
    auto exercise = ext::make_shared<EuropeanExercise>(today + 2);

    for (Option::Type type : {Option::Call, Option::Put}) {
        for (Real strike : {95.0, 105.0}) {
            BOOST_TEST_CONTEXT("type: " << type << ", strike: " << strike) {
                auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);
                DiscreteAveragingAsianOption option(Average::Arithmetic, fixingDates, payoff,
                                                   exercise, pastFixings);
                option.setPricingEngine(engine);

                // Today's fixing equals spot, so the average is (5 * 100 + 100) / 6.
                DiscountFactor discount = rTS->discount(exercise->lastDate());
                Real expected = (*payoff)(100.0) * discount;
                Real expectedDelta = expected > 0.0 ? Real(int(type) * discount / 6.0) : Real(0.0);
                QL_CHECK_SMALL(option.NPV() - expected, 1.0e-12);
                QL_CHECK_SMALL(option.delta() - expectedDelta, 1.0e-12);
                BOOST_CHECK_EQUAL(option.gamma(), 0.0);
                BOOST_CHECK_EQUAL(option.result<Real>("sigma"), 0.0);
                auto spotVols = option.result<std::vector<Real>>("spotVols");
                BOOST_REQUIRE_EQUAL(spotVols.size(), 1);
                QL_CHECK_SMALL(spotVols.front() - 0.25, 1.0e-12);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testTurnbullWakemanAsianEngine) {

    BOOST_TEST_MESSAGE("Testing Turnbull-Wakeman engine for discrete-time arithmetic average-rate "
                       "Asians options with term structure support...");

    // Data from Haug, "Option Pricing Formulas", Table 4-28, p.201
    // Type, underlying, strike, b, rfRate, t1, expiry, fixings, base vol, slope, expected result
    DiscreteAverageDataTermStructure cases[] = {
        {Option::Call, 100, 80, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "flat", 19.5152},
        {Option::Call, 100, 80, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "up", 19.5063},
        {Option::Call, 100, 80, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "down", 19.5885},
        {Option::Put, 100, 80, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "flat", 0.0090},
        {Option::Put, 100, 80, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "up", 0.0001},
        {Option::Put, 100, 80, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "down", 0.0823},

        {Option::Call, 100, 90, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "flat", 10.1437},
        {Option::Call, 100, 90, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "up", 9.8313},
        {Option::Call, 100, 90, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "down", 10.7062},
        {Option::Put, 100, 90, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "flat", 0.3906},
        {Option::Put, 100, 90, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "up", 0.0782},
        {Option::Put, 100, 90, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "down", 0.9531},

        {Option::Call, 100, 100, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "flat", 3.2700},
        {Option::Call, 100, 100, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "up", 2.2819},
        {Option::Call, 100, 100, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "down", 4.3370},
        {Option::Put, 100, 100, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "flat", 3.2700},
        {Option::Put, 100, 100, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "up", 2.2819},
        {Option::Put, 100, 100, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "down", 4.3370},

        {Option::Call, 100, 110, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "flat", 0.5515},
        {Option::Call, 100, 110, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "up", 0.1314},
        {Option::Call, 100, 110, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "down", 1.2429},
        {Option::Put, 100, 110, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "flat", 10.3046},
        {Option::Put, 100, 110, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "up", 9.8845},
        {Option::Put, 100, 110, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "down", 10.9960},

        {Option::Call, 100, 120, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "flat", 0.0479},
        {Option::Call, 100, 120, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "up", 0.0016},
        {Option::Call, 100, 120, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "down", 0.2547},
        {Option::Put, 100, 120, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "flat", 19.5541},
        {Option::Put, 100, 120, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "up", 19.5078},
        {Option::Put, 100, 120, 0, 0.05, 1.0 / 52, 0.5, 26, 0.2, "down", 19.7609}};

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    for (auto& l : cases) {
        Time dt = (l.expiry - l.first) / (l.fixings - 1);
        std::vector<Date> fixingDates(l.fixings);
        fixingDates[0] = today + timeToDays(l.first, 360);

        for (Size i = 1; i < l.fixings; i++) {
            fixingDates[i] = today + timeToDays(i * dt + l.first, 360);
        }

        // Set up market data
        auto spot = ext::make_shared<SimpleQuote>(l.underlying);
        auto qTS = flatRate(today, l.b + l.riskFreeRate, dc);
        auto rTS = flatRate(today, l.riskFreeRate, dc);
        ext::shared_ptr<BlackVolTermStructure> volTS;
        Volatility volSlope = 0.005;
        if (l.slope == "flat") {
            volTS = flatVol(today, l.volatility, dc);
        } else if (l.slope == "up") {
            std::vector<Volatility> volatilities(l.fixings);
            for (Size i = 0; i < l.fixings; ++i) {
                // Loop to fill a vector of vols from 7.5 % to 20 %
                volatilities[i] = l.volatility - (l.fixings - 1) * volSlope + i * volSlope;
            }
            volTS =
                ext::make_shared<BlackVarianceCurve>(today, fixingDates, volatilities, dc, true);
        } else if (l.slope == "down") {
            std::vector<Volatility> volatilities(l.fixings);
            for (Size i = 0; i < l.fixings; ++i) {
                // Loop to fill a vector of vols from 32.5 % to 20 %
                volatilities[i] = l.volatility + (l.fixings - 1) * volSlope - i * volSlope;
            }
            volTS =
                ext::make_shared<BlackVarianceCurve>(today, fixingDates, volatilities, dc, false);
        } else {
            QL_FAIL("unexpected slope type in engine test case");
        }

        Average::Type averageType = Average::Arithmetic;

        ext::shared_ptr<StrikedTypePayoff> payoff(new PlainVanillaPayoff(l.type, l.strike));

        Date maturity = today + timeToDays(l.expiry, 360);

        ext::shared_ptr<Exercise> exercise(new EuropeanExercise(maturity));

        ext::shared_ptr<BlackScholesMertonProcess> stochProcess(new BlackScholesMertonProcess(
            Handle<Quote>(spot), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
            Handle<BlackVolTermStructure>(volTS)));

        // Construct engine
        ext::shared_ptr<PricingEngine> engine(
            new TurnbullWakemanAsianEngine(stochProcess));

        DiscreteAveragingAsianOption option(averageType, 0, 0, fixingDates, payoff, exercise);
        option.setPricingEngine(engine);

        Real calculated = option.NPV();
        Real expected = l.result;
        Real tolerance = 2.5e-3;
        Real error = std::fabs(expected - calculated);
        if (error > tolerance) {
            BOOST_ERROR(
                "Failed to reproduce expected NPV:"
                << "\n    type:            " << l.type << "\n    spot:            " << l.underlying
                << "\n    strike:          " << l.strike << "\n    dividend yield:  "
                << l.b + l.riskFreeRate << "\n    risk-free rate:  " << l.riskFreeRate
                << "\n    volatility:      " << l.volatility << "\n    slope:           " << l.slope
                << "\n    reference date:  " << today << "\n    expiry:          " << l.expiry
                << "\n    expected value:  " << expected << "\n    calculated:      " << calculated
                << "\n    error:           " << error);
        }

        // Compare greeks to numerical greeks
        Real dS = 0.001;
        Real delta = option.delta();
        Real gamma = option.gamma();

        auto spotUp = ext::make_shared<SimpleQuote>(l.underlying+dS);
        auto spotDown = ext::make_shared<SimpleQuote>(l.underlying-dS);

        ext::shared_ptr<BlackScholesMertonProcess> stochProcessUp(new BlackScholesMertonProcess(
            Handle<Quote>(spotUp), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
            Handle<BlackVolTermStructure>(volTS)));

        ext::shared_ptr<BlackScholesMertonProcess> stochProcessDown(new BlackScholesMertonProcess(
            Handle<Quote>(spotDown), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
            Handle<BlackVolTermStructure>(volTS)));

        ext::shared_ptr<PricingEngine> engineUp(
            new TurnbullWakemanAsianEngine(stochProcessUp));

        ext::shared_ptr<PricingEngine> engineDown(
            new TurnbullWakemanAsianEngine(stochProcessDown));

        option.setPricingEngine(engineUp);
        Real calculatedUp = option.NPV();

        option.setPricingEngine(engineDown);
        Real calculatedDown = option.NPV();

        Real deltaBump = (calculatedUp - calculatedDown) / (2 * dS);
        Real gammaBump = (calculatedUp + calculatedDown - 2*calculated) / (dS * dS);

        tolerance = 1.0e-6;
        Real deltaError = std::fabs(deltaBump - delta);
        if (deltaError > tolerance) {
            BOOST_ERROR(
                "Analytical delta failed to match bump delta:"
                << "\n    type:            " << l.type << "\n    spot:            " << l.underlying
                << "\n    strike:          " << l.strike << "\n    dividend yield:  "
                << l.b + l.riskFreeRate << "\n    risk-free rate:  " << l.riskFreeRate
                << "\n    volatility:      " << l.volatility << "\n    slope:           " << l.slope
                << "\n    reference date:  " << today << "\n    expiry:          " << l.expiry
                << "\n    analytic delta:  " << delta << "\n    bump delta:      " << deltaBump
                << "\n    error:           " << deltaError);
        }

        Real gammaError = std::fabs(gammaBump - gamma);
        if (gammaError > tolerance) {
            BOOST_ERROR(
                "Analytical gamma failed to match bump gamma:"
                << "\n    type:            " << l.type << "\n    spot:            " << l.underlying
                << "\n    strike:          " << l.strike << "\n    dividend yield:  "
                << l.b + l.riskFreeRate << "\n    risk-free rate:  " << l.riskFreeRate
                << "\n    volatility:      " << l.volatility << "\n    slope:           " << l.slope
                << "\n    reference date:  " << today << "\n    expiry:          " << l.expiry
                << "\n    analytic gamma:  " << gamma << "\n    bump gamma:      " << gammaBump
                << "\n    error:           " << gammaError);
        }
    }
}

BOOST_AUTO_TEST_CASE(testLevyEngine) {

    BOOST_TEST_MESSAGE("Testing Levy engine for Asians options...");

    // data from Haug, "Option Pricing Formulas", p.99-100
    ContinuousAverageData cases[] = {
        { Option::Call, 6.80, 6.80, 6.90, 0.09, 0.07, 0.14, 180, 0, 0.0944 },
        { Option::Put,  6.80, 6.80, 6.90, 0.09, 0.07, 0.14, 180, 0, 0.2237 },
        { Option::Call, 100.0, 100.0, 95.0, 0.05, 0.1, 0.15, 270, 0, 7.0544 },
        { Option::Call, 100.0, 100.0, 95.0, 0.05, 0.1, 0.15, 270, 90, 5.6731 },
        { Option::Call, 100.0, 100.0, 95.0, 0.05, 0.1, 0.15, 270, 180, 5.0806 },
        { Option::Call, 100.0, 100.0, 95.0, 0.05, 0.1, 0.35, 270, 0, 10.1213 },
        { Option::Call, 100.0, 100.0, 95.0, 0.05, 0.1, 0.35, 270, 90, 6.9705 },
        { Option::Call, 100.0, 100.0, 95.0, 0.05, 0.1, 0.35, 270, 180, 5.1411 },
        { Option::Call, 100.0, 100.0, 100.0, 0.05, 0.1, 0.15, 270, 0, 3.7845 },
        { Option::Call, 100.0, 100.0, 100.0, 0.05, 0.1, 0.15, 270, 90, 1.9964 },
        { Option::Call, 100.0, 100.0, 100.0, 0.05, 0.1, 0.15, 270, 180, 0.6722 },
        { Option::Call, 100.0, 100.0, 100.0, 0.05, 0.1, 0.35, 270, 0, 7.5038 },
        { Option::Call, 100.0, 100.0, 100.0, 0.05, 0.1, 0.35, 270, 90, 4.0687 },
        { Option::Call, 100.0, 100.0, 100.0, 0.05, 0.1, 0.35, 270, 180, 1.4222 },
        { Option::Call, 100.0, 100.0, 105.0, 0.05, 0.1, 0.15, 270, 0, 1.6729 },
        { Option::Call, 100.0, 100.0, 105.0, 0.05, 0.1, 0.15, 270, 90, 0.3565 },
        { Option::Call, 100.0, 100.0, 105.0, 0.05, 0.1, 0.15, 270, 180, 0.0004 },
        { Option::Call, 100.0, 100.0, 105.0, 0.05, 0.1, 0.35, 270, 0, 5.4071 },
        { Option::Call, 100.0, 100.0, 105.0, 0.05, 0.1, 0.35, 270, 90, 2.1359 },
        { Option::Call, 100.0, 100.0, 105.0, 0.05, 0.1, 0.35, 270, 180, 0.1552 }
    };

    DayCounter dc = Actual360();
    Date today = Settings::instance().evaluationDate();

    for (auto& l : cases) {

        auto spot = ext::make_shared<SimpleQuote>(l.spot);
        auto qTS = flatRate(today, l.dividendYield, dc);
        auto rTS = flatRate(today, l.riskFreeRate, dc);
        auto volTS = flatVol(today, l.volatility, dc);

        Average::Type averageType = Average::Arithmetic;
        ext::shared_ptr<Quote> average(new SimpleQuote(l.currentAverage));

        ext::shared_ptr<StrikedTypePayoff> payoff(new PlainVanillaPayoff(l.type, l.strike));

        Date startDate = today - l.elapsed;
        Date maturity = startDate + l.length;

        ext::shared_ptr<Exercise> exercise(new EuropeanExercise(maturity));

        ext::shared_ptr<BlackScholesMertonProcess> stochProcess(new
                                                                BlackScholesMertonProcess(Handle<Quote>(spot),
                                                                                          Handle<YieldTermStructure>(qTS),
                                                                                          Handle<YieldTermStructure>(rTS),
                                                                                          Handle<BlackVolTermStructure>(volTS)));

        auto engine = ext::make_shared<ContinuousArithmeticAsianLevyEngine>(
                stochProcess, Handle<Quote>(average));

        ContinuousAveragingAsianOption option(averageType, startDate,
                                              payoff, exercise);
        option.setPricingEngine(engine);

        Real calculated = option.NPV();
        Real expected = l.result;
        Real tolerance = 1.0e-4;
        Real error = std::fabs(expected-calculated);
        if (error > tolerance) {
            BOOST_ERROR(
                "Asian option with Levy engine:"
                << "\n    spot:            " << l.spot << "\n    current average: "
                << l.currentAverage << "\n    strike:          " << l.strike
                << "\n    dividend yield:  " << l.dividendYield << "\n    risk-free rate:  "
                << l.riskFreeRate << "\n    volatility:      " << l.volatility
                << "\n    reference date:  " << today << "\n    length:          " << l.length
                << "\n    elapsed:         " << l.elapsed << "\n    expected value:  " << expected
                << "\n    calculated:      " << calculated << "\n    error:           " << error);
        }
    }
}

BOOST_AUTO_TEST_CASE(testLevyZeroVolatility) {
    BOOST_TEST_MESSAGE("Testing the deterministic limit of the Levy Asian engine...");

    const Date today(20, October, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc = Actual360();
    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto vol = ext::make_shared<SimpleQuote>(0.0);
    auto q = ext::make_shared<SimpleQuote>(0.05);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spot), Handle<YieldTermStructure>(flatRate(today, q, dc)),
        Handle<YieldTermStructure>(flatRate(today, 0.05, dc)),
        Handle<BlackVolTermStructure>(flatVol(today, vol, dc)));
    auto average = ext::make_shared<SimpleQuote>(97.0);
    auto engine = ext::make_shared<ContinuousArithmeticAsianLevyEngine>(
        process, Handle<Quote>(average));
    auto exercise = ext::make_shared<EuropeanExercise>(today + 360);

    const Volatility previousCutoff = std::sqrt(QL_EPSILON);
    const Volatility sigmaValues[] = {
        0.0, 1.0e-8, 0.99 * previousCutoff, previousCutoff, 1.01 * previousCutoff,
        2.0 * previousCutoff, 1.0e-7
    };
    for (Integer elapsed : {0, 180}) {
        for (auto type : {Option::Call, Option::Put}) {
            for (Real strike : {30.0, 90.0, 100.0, 110.0}) {
                auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);
                ContinuousAveragingAsianOption option(
                    Average::Arithmetic, today - elapsed, payoff, exercise);
                option.setPricingEngine(engine);
                for (Rate yield : {0.05, 0.02, 0.08}) {
                    q->setValue(yield);
                    // Integrate the deterministic forward S(t)=100 exp((r-q)t),
                    // and combine it with the already observed running average.
                    const Real b = 0.05 - yield;
                    const Real futureIntegral = b == 0.0 ? Real(100.0) :
                        Real(100.0 * std::expm1(b) / b);
                    const Real mean = (97.0 * elapsed / 360.0 + futureIntegral) /
                                      (1.0 + elapsed / 360.0);
                    const Real expected = std::exp(-0.05) * (*payoff)(mean);
                    for (Volatility sigma : sigmaValues) {
                        vol->setValue(sigma);
                        const Real calculated = option.NPV();
                        BOOST_CHECK(std::isfinite(calculated));
                        // At the kink the true time value is O(sigma * spot).
                        const Real tolerance = sigma == 0.0 ? 1.0e-12 : 1.0e-5;
                        BOOST_CHECK_MESSAGE(std::fabs(calculated - expected) < tolerance,
                                            "Levy " << type << ", elapsed=" << elapsed
                                            << ", strike=" << strike << ", q=" << yield
                                            << ", vol=" << sigma << ": calculated "
                                            << calculated << ", expected " << expected);
                    }
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testLevyLowVolatilityContinuity) {
    BOOST_TEST_MESSAGE("Testing continuity of the Levy Asian engine at zero volatility...");

    const Date today(20, October, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc = Actual360();
    auto vol = ext::make_shared<SimpleQuote>(0.0);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)),
        Handle<YieldTermStructure>(flatRate(today, 0.05, dc)),
        Handle<YieldTermStructure>(flatRate(today, 0.05, dc)),
        Handle<BlackVolTermStructure>(flatVol(today, vol, dc)));
    auto engine = ext::make_shared<ContinuousArithmeticAsianLevyEngine>(
        process, Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)));

    for (Integer elapsed : {0, 180}) {
        for (auto type : {Option::Call, Option::Put}) {
            ContinuousAveragingAsianOption option(
                Average::Arithmetic, today - elapsed,
                ext::make_shared<PlainVanillaPayoff>(type, 100.0),
                ext::make_shared<EuropeanExercise>(today + 360));
            option.setPricingEngine(engine);
            vol->setValue(0.0);
            QL_CHECK_SMALL(option.NPV(), 1.0e-12);
            // At zero carry Var(A_future) ~ (100/T)^2 sigma^2/3.
            // An ATM call or put has value ~ discount * stddev / sqrt(2*pi).
            const Real slope = std::exp(-0.05) * 100.0 /
                               ((1.0 + elapsed / 360.0) * std::sqrt(6.0 * M_PI));
            Real previous = QL_MAX_REAL;
            for (Volatility sigma : {1.0e-3, 1.0e-4, 1.0e-5, 1.0e-6, 1.0e-7, 1.0e-8}) {
                vol->setValue(sigma);
                const Real npv = option.NPV();
                BOOST_TEST_CONTEXT("type=" << type << ", elapsed=" << elapsed
                                   << ", vol=" << sigma) {
                    BOOST_CHECK(std::isfinite(npv));
                    BOOST_CHECK_GT(npv, 0.0);
                    BOOST_CHECK_LT(npv, previous);
                    QL_CHECK_SMALL(npv / sigma - slope, 1.0e-5);
                }
                previous = npv;
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testLevyVarianceReference) {
    BOOST_TEST_MESSAGE("Testing Levy prices against integrated covariance...");

    const Date today(20, October, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc = Actual360();
    auto q = ext::make_shared<SimpleQuote>(0.05);
    auto vol = ext::make_shared<SimpleQuote>(1.0e-3);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(100.0)),
        Handle<YieldTermStructure>(flatRate(today, q, dc)),
        Handle<YieldTermStructure>(flatRate(today, 0.05, dc)),
        Handle<BlackVolTermStructure>(flatVol(today, vol, dc)));
    auto engine = ext::make_shared<ContinuousArithmeticAsianLevyEngine>(
        process, Handle<Quote>(ext::make_shared<SimpleQuote>(97.0)));
    const GaussLegendreIntegration integrate(32);

    const auto checkPrice = [&](Integer remaining, Integer elapsed, Real b, Volatility sigma) {
        const Real tau = remaining / 360.0;
        const Real T = tau + elapsed / 360.0;
        const Real x = b * tau;
        const Real w = sigma * sigma * tau;
        const Real meanFactor = 100.0 * tau / T;
        q->setValue(0.05 - b);
        vol->setValue(sigma);
        const Real mean = meanFactor / 2.0 * integrate([&](Real u) {
            return std::exp(x * (u + 1.0) / 2.0);
        });
        const Real strike = (T - tau) / T * 97.0 + mean;
        ContinuousAveragingAsianOption option(
            Average::Arithmetic, today - elapsed,
            ext::make_shared<PlainVanillaPayoff>(Option::Call, strike),
            ext::make_shared<EuropeanExercise>(today + remaining));
        option.setPricingEngine(engine);
        // Integrate the covariance over the normalized triangle 0 <= s <= t <= 1.
        const Real variance = 2.0 * meanFactor * meanFactor * integrate([&](Real u) {
            const Real t = (u + 1.0) / 2.0;
            return t / 4.0 * integrate([&](Real v) {
                const Real s = t * (v + 1.0) / 2.0;
                return std::exp(x * (s + t)) * std::expm1(w * s);
            });
        });
        const Real logVariance = std::log1p(variance / (mean * mean));
        const Real expected = blackFormula(
            Option::Call, mean, mean, std::sqrt(logVariance), std::exp(-0.05 * tau));
        const Real calculated = option.NPV();
        BOOST_TEST_CONTEXT("remaining=" << remaining << ", elapsed=" << elapsed
                           << ", carry=" << b << ", vol=" << sigma) {
            BOOST_CHECK(std::isfinite(calculated));
            // Allow for quadrature and pricing roundoff across platforms.
            QL_CHECK_SMALL(calculated - expected, 2.0e-11);
        }
    };

    for (Integer elapsed : {0, 180}) {
        // Include near-zero carry, both signs, and the series scaling boundary.
        for (Real b : {0.0, -1.0e-10, 1.0e-10, -0.03, 0.03, -1.0, 1.0}) {
            for (Volatility sigma : {1.0e-8, 1.0e-3, std::sqrt(0.499), std::sqrt(0.501)})
                checkPrice(360, elapsed, b, sigma);
        }
        for (Integer remaining : {1, 10800}) {
            for (Real b : {-0.03, 0.0, 0.03})
                checkPrice(remaining, elapsed, b, 1.0e-3);
        }
    }
}

BOOST_AUTO_TEST_CASE(testVecerEngine) {
    BOOST_TEST_MESSAGE("Testing Vecer engine for Asian options...");

    VecerData cases[] = {
        { 1.9, 0.05,   0.5,  2.0, 1, 0.193174, 1.0e-5 },
        { 2.0, 0.05,   0.5,  2.0, 1, 0.246416, 1.0e-5 },
        { 2.1, 0.05,   0.5,  2.0, 1, 0.306220, 1.0e-4 },
        { 2.0, 0.02,   0.1,  2.0, 1, 0.055986, 2.0e-4 },
        { 2.0, 0.18,   0.3,  2.0, 1, 0.218388, 1.0e-4 },
        { 2.0, 0.0125, 0.25, 2.0, 2, 0.172269, 1.0e-4 },
        { 2.0, 0.05,   0.5,  2.0, 2, 0.350095, 2.0e-4 }
    };

    Date today = Settings::instance().evaluationDate();
    DayCounter dayCounter = Actual360();

    Option::Type type = Option::Call;
    Handle<YieldTermStructure> q(flatRate(today, 0.0, dayCounter));

    Size timeSteps = 200;
    Size assetSteps = 200;

    for (auto& i : cases) {
        Handle<Quote> u(ext::make_shared<SimpleQuote>(i.spot));
        Handle<YieldTermStructure> r(flatRate(today, i.riskFreeRate, dayCounter));
        Handle<BlackVolTermStructure> sigma(flatVol(today, i.volatility, dayCounter));
        auto process =
            ext::make_shared<BlackScholesMertonProcess>(u, q, r, sigma);

        Date maturity = today + i.length * 360;
        ext::shared_ptr<Exercise> exercise =
            ext::make_shared<EuropeanExercise>(maturity);
        ext::shared_ptr<StrikedTypePayoff> payoff =
            ext::make_shared<PlainVanillaPayoff>(type, i.strike);
        Handle<Quote> average(ext::make_shared<SimpleQuote>(0.0));

        ContinuousAveragingAsianOption option(Average::Arithmetic,
                                              payoff, exercise);
        option.setPricingEngine(
            ext::make_shared<ContinuousArithmeticAsianVecerEngine>(
                process,average,today,timeSteps,assetSteps,-1.0,1.0));

        Real calculated = option.NPV();
        Real error = std::fabs(calculated - i.result);
        if (error > i.tolerance)
            BOOST_ERROR("Failed to reproduce expected NPV"
                        << "\n    calculated: " << calculated << "\n    expected:   " << i.result
                        << "\n    expected:   " << i.result << "\n    error:      " << error
                        << "\n    tolerance:  " << i.tolerance);
    }
}

BOOST_AUTO_TEST_CASE(testAnalyticContinuousGeometricAveragePriceHeston) {

    BOOST_TEST_MESSAGE("Testing analytic continuous geometric Asians under Heston...");

    // data from "Pricing of Geometric Asian Options under Heston's Stochastic
    // Volatility Model", Kim & Wee, Quantitative Finance, 14:10, 1795-1809, 2011

    // 73, 348 and 1095 are 0.2, 1.5 and 3.0 years respectively in Actual365Fixed
    Time days[] =    {73, 73, 73, 73, 73, 548, 548, 548, 548, 548, 1095, 1095, 1095, 1095, 1095};
    Real strikes[] = {90.0, 95.0, 100.0, 105.0, 110.0, 90.0, 95.0, 100.0, 105.0, 110.0, 90.0, 95.0,
                      100.0, 105.0, 110.0};

    // Prices from Table 1 (params obey Feller condition)
    Real prices[] =  {10.6571, 6.5871, 3.4478, 1.4552, 0.4724, 16.5030, 13.7625, 11.3374, 9.2245,
                     7.4122, 20.5102, 18.3060, 16.2895, 14.4531, 12.7882};

    // Prices from Table 4 (params do not obey Feller condition)
    Real prices_2[] =  {10.6425, 6.4362, 3.1578, 1.1936, 0.3609, 14.9955, 11.6707, 8.7767, 6.3818,
                       4.5118, 18.1219, 15.2009, 12.5707, 10.2539, 8.2611};

    // 0.2 and 3.0 match to 1e-4. Unfortunatly 1.5 corresponds to 547.5 days, 547 and 548
    // bound the expected answer but are both out by ~5e-3
    Real tolerance = 1.0e-2;

    DayCounter dc = Actual365Fixed();
    Date today = Settings::instance().evaluationDate();
    Option::Type type(Option::Call);
    Average::Type averageType = Average::Geometric;

    Handle<Quote> spot(ext::shared_ptr<Quote>(new SimpleQuote(100)));
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.05);
    auto rTS = flatRate(today, rRate, dc);

    Real v0 = 0.09;
    Real kappa = 1.15;
    Real theta = 0.348;
    Real sigma = 0.39;
    Real rho = -0.64;

    ext::shared_ptr<HestonProcess> hestonProcess(new
                                                 HestonProcess(Handle<YieldTermStructure>(rTS), Handle<YieldTermStructure>(qTS),
                                                               spot, v0, kappa, theta, sigma, rho));

    ext::shared_ptr<AnalyticContinuousGeometricAveragePriceAsianHestonEngine> engine(new
                                                                                     AnalyticContinuousGeometricAveragePriceAsianHestonEngine(hestonProcess));

    for (Size i=0; i<std::size(strikes); i++) {
        Real strike = strikes[i];
        Time day = days[i];
        Real expected = prices[i];

        Date expiryDate = today + day*Days;

        ext::shared_ptr<Exercise> europeanExercise(new EuropeanExercise(expiryDate));
        ext::shared_ptr<StrikedTypePayoff> payoff(new PlainVanillaPayoff(type, strike));

        ContinuousAveragingAsianOption option(averageType, payoff, europeanExercise);
        option.setPricingEngine(engine);

        Real calculated = option.NPV();

        if (std::fabs(calculated-expected) > tolerance) {
            REPORT_FAILURE("value", averageType, 1.0, 0.0,
                           std::vector<Date>(), payoff, europeanExercise, spot->value(),
                           qRate->value(), rRate->value(), today,
                           std::sqrt(v0), expected, calculated, tolerance);
        }
    }

    Real v0_2 = 0.09;
    Real kappa_2 = 2.0;
    Real theta_2 = 0.09;
    Real sigma_2 = 1.0;
    Real rho_2 = -0.3;

    ext::shared_ptr<HestonProcess> hestonProcess_2(new
                                                   HestonProcess(Handle<YieldTermStructure>(rTS), Handle<YieldTermStructure>(qTS),
                                                                 spot, v0_2, kappa_2, theta_2, sigma_2, rho_2));

    ext::shared_ptr<AnalyticContinuousGeometricAveragePriceAsianHestonEngine> engine_2(new
                                                                                       AnalyticContinuousGeometricAveragePriceAsianHestonEngine(hestonProcess_2));

    for (Size i=0; i<std::size(strikes); i++) {
        Real strike = strikes[i];
        Time day = days[i];
        Real expected = prices_2[i];

        Date expiryDate = today + day*Days;

        ext::shared_ptr<Exercise> europeanExercise(new EuropeanExercise(expiryDate));
        ext::shared_ptr<StrikedTypePayoff> payoff(new PlainVanillaPayoff(type, strike));

        ContinuousAveragingAsianOption option(averageType, payoff, europeanExercise);
        option.setPricingEngine(engine_2);

        Real calculated = option.NPV();

        if (std::fabs(calculated-expected) > tolerance) {
            REPORT_FAILURE("value", averageType, 1.0, 0.0,
                           std::vector<Date>(), payoff, europeanExercise, spot->value(),
                           qRate->value(), rRate->value(), today,
                           std::sqrt(v0), expected, calculated, tolerance);
        }
    }

    // Also test the continuous data from the authors' subsequent paper

    // data from "A Recursive Method for Discretely Monitored Geometric Asian Option
    // Prices", Kim, Kim, Kim & Wee, Bull. Korean Math. Soc. 53, 733-749, 2016

    // 73, 348 and 1095 are 0.2, 1.5 and 3.0 years respectively in Actual365Fixed
    Time days_3[] =    {30, 91, 182, 365, 730, 1095, 30, 91, 182, 365, 730, 1095, 30,
                     91, 182, 365, 730, 1095};
    Real strikes_3[] = {90, 90, 90, 90, 90, 90, 100, 100, 100, 100, 100, 100, 110,
                        110, 110, 110, 110, 110};

    // 30-day options need wider tolerance due to the day-bracket issue discussed above
    Real tol_3[] =     {2.0e-2, 1.0e-2, 1.0e-2, 1.0e-2, 1.0e-2, 1.0e-2, 2.0e-2, 1.0e-2,
                    1.0e-2, 1.0e-2, 1.0e-2, 1.0e-2, 2.0e-2, 1.0e-2, 1.0e-2, 1.0e-2,
                    1.0e-2, 1.0e-2};

    // Prices from Tables 1, 2 and 3
    Real prices_3[] =  {10.1513, 10.8175, 11.8664, 13.5931, 16.0988, 17.9475, 2.0472,
                       3.5735, 5.0588, 7.1132, 9.9139, 11.9959, 0.0350, 0.4869,
                       1.3376, 2.8569, 5.2804, 7.2682};

    // Note that although these parameters look similar to the first set above, theta
    // is a factor of 10 smaller. I guess there is a mis-transcription somewhere!
    Real v0_3 = 0.09;
    Real kappa_3 = 1.15;
    Real theta_3 = 0.0348;
    Real sigma_3 = 0.39;
    Real rho_3 = -0.64;

    ext::shared_ptr<HestonProcess> hestonProcess_3(new
                                                   HestonProcess(Handle<YieldTermStructure>(rTS), Handle<YieldTermStructure>(qTS),
                                                                 spot, v0_3, kappa_3, theta_3, sigma_3, rho_3));

    ext::shared_ptr<AnalyticContinuousGeometricAveragePriceAsianHestonEngine> engine_3(new
                                                                                       AnalyticContinuousGeometricAveragePriceAsianHestonEngine(hestonProcess_3));

    for (Size i=0; i<std::size(strikes_3); i++) {
        Real strike = strikes_3[i];
        Time day = days_3[i];
        Real expected = prices_3[i];
        Real tolerance = tol_3[i];

        Date expiryDate = today + day*Days;

        ext::shared_ptr<Exercise> europeanExercise(new EuropeanExercise(expiryDate));
        ext::shared_ptr<StrikedTypePayoff> payoff(new PlainVanillaPayoff(type, strike));

        ContinuousAveragingAsianOption option(averageType, payoff, europeanExercise);
        option.setPricingEngine(engine_3);

        Real calculated = option.NPV();

        if (std::fabs(calculated-expected) > tolerance) {
            REPORT_FAILURE("value", averageType, 1.0, 0.0,
                           std::vector<Date>(), payoff, europeanExercise, spot->value(),
                           qRate->value(), rRate->value(), today,
                           std::sqrt(v0), expected, calculated, tolerance);
        }
    }

}

BOOST_AUTO_TEST_CASE(testAnalyticDiscreteGeometricAveragePriceHeston) {

    BOOST_TEST_MESSAGE("Testing analytic discrete geometric average-price Asians under Heston...");

    // 30-day options need wider tolerance due to uncertainty around what "weekly
    // fixing" dates mean over a 30-day month!
    Real tol[] =     {3.0e-2, 2.0e-2, 2.0e-2, 2.0e-2, 3.0e-2, 4.0e-2, 8.0e-2, 1.0e-2,
                  2.0e-2, 3.0e-2, 3.0e-2, 4.0e-2, 2.0e-2, 1.0e-2, 1.0e-2, 2.0e-2,
                  3.0e-2, 4.0e-2};

    DayCounter dc = Actual365Fixed();
    Date today = Settings::instance().evaluationDate();

    Handle<Quote> spot(ext::shared_ptr<Quote>(new SimpleQuote(100)));
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.05);
    auto rTS = flatRate(today, rRate, dc);

    Real v0 = 0.09;
    Real kappa = 1.15;
    Real theta = 0.0348;
    Real sigma = 0.39;
    Real rho = -0.64;

    ext::shared_ptr<HestonProcess> hestonProcess(new
                                                 HestonProcess(Handle<YieldTermStructure>(rTS), Handle<YieldTermStructure>(qTS),
                                                               spot, v0, kappa, theta, sigma, rho));

    ext::shared_ptr<AnalyticDiscreteGeometricAveragePriceAsianHestonEngine> engine(new
                                                                                   AnalyticDiscreteGeometricAveragePriceAsianHestonEngine(hestonProcess));

    AsianOptionTests::testDiscreteGeometricAveragePriceHeston(engine, tol);
}

BOOST_AUTO_TEST_CASE(testDiscreteGeometricAveragePriceHestonPastFixings) {

    BOOST_TEST_MESSAGE("Testing Analytic vs MC for seasoned discrete geometric Asians under Heston...");

    // 30-day options need wider tolerance due to uncertainty around what "weekly
    // fixing" dates mean over a 30-day month!

    int days[] =           {30, 90, 180, 360, 720};
    Real strikes[] =       {90, 100, 110};

    Real tol[3][5][2] = {{{
                              0.04, // strike=90, days=30, k=0
                              0.04, // strike=90, days=30, k=1
                          },
                          {
                              0.04, // strike=90, days=90, k=0
                              0.04, // strike=90, days=90, k=1
                          },
                          {
                              0.04, // strike=90, days=180, k=0
                              0.04, // strike=90, days=180, k=1
                          },
                          {
                              0.05, // strike=90, days=360, k=0
                              0.04, // strike=90, days=360, k=1
                          },
                          {
                              0.04, // strike=90, days=720, k=0
                              0.04, // strike=90, days=720, k=1
                          }},

                         {{
                              0.04, // strike=100, days=30, k=0
                              0.04, // strike=100, days=30, k=1
                          },
                          {
                              0.04, // strike=100, days=90, k=0
                              0.04, // strike=100, days=90, k=1
                          },
                          {
                              0.04, // strike=100, days=180, k=0
                              0.04, // strike=100, days=180, k=1
                          },
                          {
                              0.06, // strike=100, days=360, k=0
                              0.06, // strike=100, days=360, k=1
                          },
                          {
                              0.06, // strike=100, days=720, k=0
                              0.05, // strike=100, days=720, k=1
                          }},

                         {{
                              0.04, // strike=110, days=30, k=0
                              0.04, // strike=110, days=30, k=1
                          },
                          {
                              0.04, // strike=110, days=90, k=0
                              0.04, // strike=110, days=90, k=1
                          },
                          {
                              0.04, // strike=110, days=180, k=0
                              0.04, // strike=110, days=180, k=1
                          },
                          {
                              0.05, // strike=110, days=360, k=0
                              0.04, // strike=110, days=360, k=1
                          },
                          {
                              0.06, // strike=110, days=720, k=0
                              0.05, // strike=110, days=720, k=1
                          }}};

    DayCounter dc = Actual365Fixed();
    Date today = Settings::instance().evaluationDate();

    Handle<Quote> spot(ext::shared_ptr<Quote>(new SimpleQuote(100)));
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    auto qTS = flatRate(today, qRate, dc);
    auto rRate = ext::make_shared<SimpleQuote>(0.05);
    auto rTS = flatRate(today, rRate, dc);

    Real v0 = 0.09;
    Real kappa = 1.15;
    Real theta = 0.0348;
    Real sigma = 0.39;
    Real rho = -0.64;

    ext::shared_ptr<HestonProcess> hestonProcess(new
                                                 HestonProcess(Handle<YieldTermStructure>(rTS), Handle<YieldTermStructure>(qTS),
                                                               spot, v0, kappa, theta, sigma, rho));

    ext::shared_ptr<AnalyticDiscreteGeometricAveragePriceAsianHestonEngine> analyticEngine(new
                                                                                           AnalyticDiscreteGeometricAveragePriceAsianHestonEngine(hestonProcess));

    ext::shared_ptr<PricingEngine> mcEngine =
        MakeMCDiscreteGeometricAPHestonEngine<LowDiscrepancy>(hestonProcess)
            .withSamples(8191)
            .withSeed(43);

    Option::Type type(Option::Call);
    Average::Type averageType = Average::Geometric;

    for (Size strike_index = 0; strike_index < std::size(strikes); strike_index++) {

        for (Size day_index = 0; day_index < std::size(days); day_index++) {

            for (Size k=0; k<2; k++) {

                Size futureFixings = int(std::floor(days[day_index] / 30.0));
                std::vector<Date> fixingDates(futureFixings);
                Date expiryDate = today + days[day_index] * Days;

                for (int i=futureFixings-1; i>=0; i--) {
                    fixingDates[i] = expiryDate - i * 30;
                }

                ext::shared_ptr<Exercise> europeanExercise(new EuropeanExercise(expiryDate));
                ext::shared_ptr<StrikedTypePayoff> payoff(new PlainVanillaPayoff(type, strikes[strike_index]));

                Real runningAccumulator = 1.0;
                Size pastFixingsCount = 0;
                if (k == 0) {
                    runningAccumulator = 100.0;
                    pastFixingsCount = 1;
                } else {
                    runningAccumulator = 95.0 * 100.0 * 105.0;
                    pastFixingsCount = 3;
                }

                DiscreteAveragingAsianOption option(averageType, runningAccumulator, pastFixingsCount,
                                                    fixingDates, payoff, europeanExercise);

                option.setPricingEngine(analyticEngine);
                Real analyticPrice = option.NPV();

                option.setPricingEngine(mcEngine);
                Real mcPrice = option.NPV();

                auto tolerance = tol[strike_index][day_index][k];

                if (std::fabs(analyticPrice-mcPrice) > tolerance) {
                    REPORT_FAILURE("value", averageType, runningAccumulator, pastFixingsCount,
                                   std::vector<Date>(), payoff, europeanExercise, spot->value(),
                                   qRate->value(), rRate->value(), today,
                                   std::sqrt(v0), analyticPrice, mcPrice, tolerance);
                }
            }
        }
    }
}


BOOST_AUTO_TEST_CASE(testChoiAsianEngineVsMC) {
    BOOST_TEST_MESSAGE("Testing ChoiAsianEngine against Monte-Carlo pricer...");

    const DayCounter dc = Actual365Fixed();
    const Date today = Date(5, January, 2025);
    const Date maturity = today + Period(13, Months);

    std::vector<Date> fixingDates(1, today + Period(1, Months));
    while (fixingDates.back() < maturity - Period(1, Months))
        fixingDates.push_back(fixingDates.back() + Period(1, Months));

    const Size pastFixingsCount = 2;
    const Real runningAccumulator =  pastFixingsCount*97.0;

    const auto payoff
        = ext::make_shared<PlainVanillaPayoff>(Option::Call, 110);
    const auto exercise
        = ext::make_shared<EuropeanExercise>(maturity);

    DiscreteAveragingAsianOption option(
        Average::Arithmetic, runningAccumulator, pastFixingsCount,
        fixingDates, payoff,  exercise
    );

    // market data is constant in time
    auto process
        = ext::make_shared<BlackScholesMertonProcess>(
            Handle<Quote>(ext::make_shared<SimpleQuote>(100)),
            Handle<YieldTermStructure>(flatRate(today, 0.035, dc)),
            Handle<YieldTermStructure>(flatRate(today, 0.1, dc)),
            Handle<BlackVolTermStructure>(flatVol(today, 0.5, dc))
    );

    option.setPricingEngine(
        MakeMCDiscreteArithmeticAPEngine<LowDiscrepancy>(process)
           .withSamples(32000).withSeed(43)
    );
    Real expected = option.NPV();

    option.setPricingEngine(
        ext::make_shared<ChoiAsianEngine>(process, 20, 2 << 12)
    );
    Real calculated = option.NPV();
    Real diff = std::abs(calculated-expected);
    Real tol = 0.01;

    if (diff > tol)
        REPORT_FAILURE("value", Average::Arithmetic, runningAccumulator, pastFixingsCount,
                       fixingDates, payoff, exercise, process->x0(),
                       0.035, 0.1, today, 0.5, expected, calculated, tol);

    // market data is not constant in time
    process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(ext::make_shared<SimpleQuote>(100)),
        Handle<YieldTermStructure>(
            ext::make_shared<ZeroCurve>(
                std::vector<Date>({today, today + Period(3, Months), today + Period(13, Months)}),
                std::vector<Real>({0.1, 0.0, 0.15}),
                dc, Calendar()
            )
        ),
        Handle<YieldTermStructure>(
            ext::make_shared<ZeroCurve>(
                std::vector<Date>({today, today + Period(3, Months), today + Period(13, Months)}),
                std::vector<Real>({0.1, 0.2, 0.05}),
                dc)),
        Handle<BlackVolTermStructure>(
            ext::make_shared<BlackVarianceCurve>(
                today,
                std::vector<Date>({today + Period(1, Days), today + Period(100, Days), today + Period(13, Months)}),
                std::vector<Real>({0.25, 0.5, 0.4}),
                dc
            )
        )
    );

    option.setPricingEngine(
        MakeMCDiscreteArithmeticAPEngine<LowDiscrepancy>(process)
           .withSamples(32000).withSeed(43)
    );
    expected = option.NPV();

    option.setPricingEngine(
        ext::make_shared<ChoiAsianEngine>(process, 20, 2 << 12)
    );
    calculated = option.NPV();

    diff = std::abs(calculated-expected);
    tol = 0.01;

    if (diff > tol)
        REPORT_FAILURE(
            "value", Average::Arithmetic, runningAccumulator, pastFixingsCount,
            fixingDates, payoff, exercise, process->x0(),
            0.0, 0.0, today, 0.0, expected, calculated, tol);
}

BOOST_AUTO_TEST_CASE(testChoiAsianEngineSpecialCases) {
    BOOST_TEST_MESSAGE("Testing special cases for ChoiAsianEngine...");

    const DayCounter dc = Actual365Fixed();
    const Date today = Date(5, January, 2025);
    const Date maturity = today + Period(1, Years);

    const Size pastFixingsCount = 2;
    const Real runningAccumulator =  pastFixingsCount*97.0;

    std::vector<Date> fixingDates({today, today + Period(3, Weeks)});

    const Handle<YieldTermStructure> rTS(flatRate(today, 0.2, dc));
    const Handle<YieldTermStructure> qTS(flatRate(today, 0.075, dc));
    const Handle<BlackVolTermStructure> vTS(flatVol(today, 0.5, dc));

    const auto process
        = ext::make_shared<BlackScholesMertonProcess>(
            Handle<Quote>(ext::make_shared<SimpleQuote>(100)),
            qTS, rTS, vTS
    );

    const ext::shared_ptr<PricingEngine> choiEngine
        = ext::make_shared<ChoiAsianEngine>(process);

    const auto payoff
        = ext::make_shared<PlainVanillaPayoff>(Option::Put, 103);
    const auto exercise
        = ext::make_shared<EuropeanExercise>(maturity);

    DiscreteAveragingAsianOption asianOption(
        Average::Arithmetic, runningAccumulator, pastFixingsCount,
        fixingDates, payoff, exercise
    );
    asianOption.setPricingEngine(choiEngine);

    Real calculated = asianOption.NPV();

    Real expected = blackFormula(
        payoff->optionType(),
        payoff->strike() - (runningAccumulator + process->x0())/(pastFixingsCount+2),
        100.0/(pastFixingsCount+2)
            *qTS->discount(fixingDates.back())/rTS->discount(fixingDates.back()),
        std::sqrt(vTS->blackVariance(fixingDates.back(), payoff->strike())),
        rTS->discount(maturity)
    );

    Real diff = std::abs(calculated - expected);
    const Real tol = 1000*QL_EPSILON;

    if (diff > tol)
        REPORT_FAILURE(
            "value", Average::Arithmetic, runningAccumulator, pastFixingsCount,
            fixingDates, payoff, exercise, process->x0(),
            0.075, 0.2, today, 0.5, expected, calculated, tol);

    fixingDates = std::vector<Date>(1, today);

    asianOption = DiscreteAveragingAsianOption(
        Average::Arithmetic, runningAccumulator, pastFixingsCount,
        fixingDates, payoff, exercise
    );
    asianOption.setPricingEngine(choiEngine);
    calculated = asianOption.NPV();

    expected = rTS->discount(maturity) * (*payoff)(
        (runningAccumulator + process->x0())/(pastFixingsCount + 1)
    );

    diff = std::abs(calculated - expected);
    if (diff > tol)
        REPORT_FAILURE(
            "value", Average::Arithmetic, runningAccumulator, pastFixingsCount,
            fixingDates, payoff, exercise, process->x0(),
            0.075, 0.2, today, 0.5, expected, calculated, tol);

    fixingDates.clear();
    asianOption = DiscreteAveragingAsianOption(
        Average::Arithmetic, runningAccumulator, pastFixingsCount,
        fixingDates, payoff, exercise
    );
    asianOption.setPricingEngine(choiEngine);
    calculated = asianOption.NPV();
    expected = rTS->discount(maturity)
        * (*payoff)(runningAccumulator/pastFixingsCount);

    diff = std::abs(calculated - expected);
    if (diff > tol)
        REPORT_FAILURE(
            "value", Average::Arithmetic, runningAccumulator, pastFixingsCount,
            fixingDates, payoff, exercise, process->x0(),
            0.075, 0.2, today, 0.5, expected, calculated, tol);
}

BOOST_AUTO_TEST_CASE(testContinuousSeasonedAsianOptions) {
    BOOST_TEST_MESSAGE("Testing seasoned continuous averaging Asian options...");

    DayCounter dc = Actual365Fixed();
    Date today(15, November, 2025);
    Date settlementDate(17, November, 2025);
    Settings::instance().evaluationDate() = today;

    // Market data
    Real spot = 100.0;
    Spread dividendYield = 0.03;
    Rate riskFreeRate = 0.06;
    Volatility volatility = 0.20;
    Date maturity(17, November, 2026);
    Date startDate(17, August, 2025);  // Started 3 months ago

    Handle<Quote> underlyingH = makeQuoteHandle(spot);
    Handle<YieldTermStructure> flatTermStructure(
        ext::make_shared<FlatForward>(settlementDate, riskFreeRate, dc));
    Handle<YieldTermStructure> flatDividendTS(
        ext::make_shared<FlatForward>(settlementDate, dividendYield, dc));
    Handle<BlackVolTermStructure> flatVolTS(
        ext::make_shared<BlackConstantVol>(settlementDate, TARGET(), volatility, dc));

    auto bsmProcess =
        ext::make_shared<BlackScholesMertonProcess>(
            underlyingH, flatDividendTS, flatTermStructure, flatVolTS);

    Real strike = 100.0;
    ext::shared_ptr<StrikedTypePayoff> payoff =
        ext::make_shared<PlainVanillaPayoff>(Option::Put, strike);
    ext::shared_ptr<Exercise> europeanExercise =
        ext::make_shared<EuropeanExercise>(maturity);

    // Test 1: Fresh (unseasoned) continuous arithmetic option
    ContinuousAveragingAsianOption freshOption(
        Average::Arithmetic,
        settlementDate,
        payoff,
        europeanExercise);

    freshOption.setPricingEngine(
        ext::make_shared<ContinuousArithmeticAsianLevyEngine>(
            bsmProcess, makeQuoteHandle(0.0)));

    Real freshNPV = freshOption.NPV();

    // Test 2: Seasoned continuous arithmetic option
    // startDate goes in the option (contract term), currentAverage goes in the engine (market data)
    Real currentAverage = 98.5;  // Running average below spot
    ContinuousAveragingAsianOption seasonedOption(
        Average::Arithmetic,
        startDate,
        payoff,
        europeanExercise);

    seasonedOption.setPricingEngine(
        ext::make_shared<ContinuousArithmeticAsianLevyEngine>(
            bsmProcess, makeQuoteHandle(currentAverage)));

    Real seasonedNPV = seasonedOption.NPV();

    // Seasoned option should be worth less than fresh option for a put
    // when current average is below strike
    if (seasonedNPV >= freshNPV) {
        BOOST_ERROR("Seasoned Asian put option NPV (" << seasonedNPV
                    << ") should be less than fresh option NPV (" << freshNPV
                    << ") when current average (" << currentAverage
                    << ") is below strike (" << strike << ")");
    }

    // Test 3: Seasoned option with high current average
    Real highAverage = 102.0;  // Running average above strike
    ContinuousAveragingAsianOption seasonedHighOption(
        Average::Arithmetic,
        startDate,
        payoff,
        europeanExercise);

    seasonedHighOption.setPricingEngine(
        ext::make_shared<ContinuousArithmeticAsianLevyEngine>(
            bsmProcess, makeQuoteHandle(highAverage)));

    Real seasonedHighNPV = seasonedHighOption.NPV();

    // Seasoned option with higher average should be worth even less
    if (seasonedHighNPV >= seasonedNPV) {
        BOOST_ERROR("Seasoned Asian put with higher average (" << highAverage
                    << ") should have lower NPV (" << seasonedHighNPV
                    << ") than seasoned option with lower average ("
                    << currentAverage << ", NPV=" << seasonedNPV << ")");
    }

    // Test 4: Continuous geometric should fail for seasoned options (not yet implemented)
    ContinuousAveragingAsianOption seasonedGeometric(
        Average::Geometric,
        startDate,
        payoff,
        europeanExercise);

    seasonedGeometric.setPricingEngine(
        ext::make_shared<AnalyticContinuousGeometricAveragePriceAsianEngine>(bsmProcess));

    bool caughtExpectedError = false;
    try {
        Real npv = seasonedGeometric.NPV();
        (void)npv;  // Suppress unused variable warning
    } catch (Error&) {
        caughtExpectedError = true;
    }

    if (!caughtExpectedError) {
        BOOST_ERROR("Seasoned continuous geometric Asian options should "
                    "throw an error (not yet implemented)");
    }
}

BOOST_AUTO_TEST_CASE(testChoiAsianZeroVolatility) {

    BOOST_TEST_MESSAGE("Testing Choi Asian options with zero volatility...");

    Date today = Settings::instance().evaluationDate();
    DayCounter dc = Actual365Fixed();
    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qTS = flatRate(today, 0.01, dc);
    auto rTS = flatRate(today, 0.03, dc);
    auto volTS = flatVol(today, 0.0, dc);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spot), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(volTS));
    auto engine = ext::make_shared<ChoiAsianEngine>(process);
    auto twEngine = ext::make_shared<TurnbullWakemanAsianEngine>(process);

    std::vector<Date> fixingDates = {today + 30, today + 60};
    auto exercise = ext::make_shared<EuropeanExercise>(today + 60);
    DiscountFactor discount = rTS->discount(exercise->lastDate());
    Real m = Real(fixingDates.size());

    // with zero variance every fixing is its forward: the average is
    // deterministic and the price is the discounted forward payoff
    Real expectedAverage = 0.0;
    for (const auto& fd : fixingDates)
        expectedAverage += spot->value() * qTS->discount(fd) / rTS->discount(fd) / m;

    for (Option::Type type : {Option::Call, Option::Put}) {
        // strike == expectedAverage exactly hits the ATM kink of this
        // deterministic average, where the delta must take BlackCalculator's
        // half-delta convention rather than 0 (q != r here, so expectedAverage
        // is not simply spot -- the exact kink strike must be derived, not
        // guessed, or the ATM branch below is silently never exercised)
        for (Real strike : std::vector<Real>{90.0, expectedAverage, 110.0}) {
            BOOST_TEST_CONTEXT("type: " << type << ", strike: " << strike) {
                auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);
                DiscreteAveragingAsianOption option(Average::Arithmetic, 0.0, 0, fixingDates,
                                                    payoff, exercise);
                option.setPricingEngine(engine);
                DiscreteAveragingAsianOption twOption(Average::Arithmetic, 0.0, 0, fixingDates,
                                                      payoff, exercise);
                twOption.setPricingEngine(twEngine);

                Real expected = (*payoff)(expectedAverage) * discount;
                QL_CHECK_SMALL(option.NPV() - expected, 1.0e-12);
                // cross-engine consistency: Turnbull-Wakeman prices the same state
                QL_CHECK_SMALL(twOption.NPV() - expected, 1.0e-12);
                Real sensitivity = discount * expectedAverage / spot->value();
                Real expectedDelta = 0.0;
                if (type == Option::Call) {
                    expectedDelta = expectedAverage > strike ? sensitivity
                        : (expectedAverage == strike ? Real(0.5 * sensitivity) : Real(0.0));
                } else {
                    expectedDelta = expectedAverage < strike ? Real(-sensitivity)
                        : (expectedAverage == strike ? Real(-0.5 * sensitivity) : Real(0.0));
                }
                QL_CHECK_SMALL(option.delta() - expectedDelta, 1.0e-12);
                BOOST_CHECK_EQUAL(option.gamma(), 0.0);
            }
        }
    }

    // call-minus-put delta at the ATM state must match the full spot
    // sensitivity (put-call parity on the deterministic average: Call - Put
    // = discount*(expectedAverage - strike) exactly, so the deltas must
    // differ by discount*expectedAverage/spot), not 0: regression for the
    // half-delta fix
    {
        auto callPayoff = ext::make_shared<PlainVanillaPayoff>(Option::Call, expectedAverage);
        auto putPayoff = ext::make_shared<PlainVanillaPayoff>(Option::Put, expectedAverage);
        DiscreteAveragingAsianOption callOption(Average::Arithmetic, 0.0, 0, fixingDates,
                                                callPayoff, exercise);
        callOption.setPricingEngine(engine);
        DiscreteAveragingAsianOption putOption(Average::Arithmetic, 0.0, 0, fixingDates,
                                               putPayoff, exercise);
        putOption.setPricingEngine(engine);
        Real parityDelta = discount * expectedAverage / spot->value();
        QL_CHECK_SMALL(callOption.delta() - putOption.delta() - parityDelta, 1.0e-12);
    }
}

BOOST_AUTO_TEST_CASE(testChoiAsianTodayFixingDelta) {

    BOOST_TEST_MESSAGE("Testing Choi Asian option delta with a fixing today...");

    // regression for a delta bug: a fixing exactly today is folded into
    // accruedAverage via process_->x0(), but that contribution still moves
    // 1-for-1 with spot (it IS today's spot), unlike a genuine historical
    // fixing -- the guaranteed-exercise delta formula must include it
    Date today = Settings::instance().evaluationDate();
    DayCounter dc = Actual365Fixed();
    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qTS = flatRate(today, 0.0, dc);
    auto rTS = flatRate(today, 0.0, dc);
    auto volTS = flatVol(today, 0.2, dc);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spot), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(volTS));
    auto engine = ext::make_shared<ChoiAsianEngine>(process);

    // one fixing today, one in 30 days, no historical fixings: with zero
    // rates every forward equals spot, so the average equals spot exactly
    // and the whole option moves 1-for-1 with spot
    std::vector<Date> fixingDates = {today, today + 30};
    auto exercise = ext::make_shared<EuropeanExercise>(today + 30);
    auto payoff = ext::make_shared<PlainVanillaPayoff>(Option::Call, 40.0);
    DiscreteAveragingAsianOption option(Average::Arithmetic, 0.0, 0, fixingDates,
                                        payoff, exercise);
    option.setPricingEngine(engine);

    QL_CHECK_SMALL(option.NPV() - (spot->value() - 40.0), 1.0e-12);
    QL_CHECK_SMALL(option.delta() - 1.0, 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testChoiAsianMixedZeroVariance) {

    BOOST_TEST_MESSAGE("Testing Choi Asian options with a zero-variance fixing "
                       "among stochastic ones...");

    Date today = Settings::instance().evaluationDate();
    DayCounter dc = Actual365Fixed();
    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qTS = flatRate(today, 0.01, dc);
    auto rTS = flatRate(today, 0.03, dc);
    // zero volatility at the first fixing date, positive afterwards
    auto volTS = ext::make_shared<BlackVarianceCurve>(
        today, std::vector<Date>{today + 30, today + 60},
        std::vector<Volatility>{0.0, 0.25}, dc);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spot), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(volTS));
    auto engine = ext::make_shared<ChoiAsianEngine>(process);
    auto twEngine = ext::make_shared<TurnbullWakemanAsianEngine>(process);

    std::vector<Date> fixingDates = {today + 30, today + 60};
    auto exercise = ext::make_shared<EuropeanExercise>(today + 60);
    DiscountFactor discount = rTS->discount(exercise->lastDate());
    Real m = Real(fixingDates.size());

    Real forward1 = spot->value() * qTS->discount(fixingDates[0])
        / rTS->discount(fixingDates[0]);
    Real forward2 = spot->value() * qTS->discount(fixingDates[1])
        / rTS->discount(fixingDates[1]);
    Real variance2 = volTS->blackVariance(fixingDates[1], 100.0);

    // the first fixing is deterministic: its forward folds into the strike and
    // the price reduces to a single Black formula on the remaining fixing
    for (Option::Type type : {Option::Call, Option::Put}) {
        for (Real strike : {45.0, 90.0, 110.0}) {
            BOOST_TEST_CONTEXT("type: " << type << ", strike: " << strike) {
                auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);
                DiscreteAveragingAsianOption option(Average::Arithmetic, 0.0, 0, fixingDates,
                                                    payoff, exercise);
                option.setPricingEngine(engine);
                DiscreteAveragingAsianOption twOption(Average::Arithmetic, 0.0, 0, fixingDates,
                                                      payoff, exercise);
                twOption.setPricingEngine(twEngine);

                Real residualStrike = strike - forward1 / m;
                Real expected = blackFormula(type, std::max<Real>(residualStrike, 0.0),
                                             forward2 / m, std::sqrt(variance2), discount);
                if (residualStrike <= 0.0 && type == Option::Call) {
                    expected = discount * ((forward1 + forward2) / m - strike);
                    // guaranteed-exercise delta regression: the deterministic
                    // first fixing's forward is still spot-sensitive (zero
                    // variance, not zero spot dependence) and must be
                    // included, not dropped
                    Real expectedDelta = discount * (forward1 + forward2) / m / spot->value();
                    QL_CHECK_SMALL(option.delta() - expectedDelta, 1.0e-12);
                }
                QL_CHECK_SMALL(option.NPV() - expected, 1.0e-12);
                // cross-engine sanity check: unlike the guaranteed-exercise
                // states in testChoiAsianNegativeEffectiveStrike, this branch
                // has genuine optionality on the single remaining stochastic
                // fixing, so Turnbull-Wakeman's moment-matching approximation
                // need not match Choi's exact Black formula to high precision
                // -- only to within its own approximation error
                QL_CHECK_SMALL(twOption.NPV() - expected, 0.05);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testChoiAsianMixedZeroVarianceMultipleStochastic) {

    BOOST_TEST_MESSAGE("Testing Choi Asian options with a deterministic fixing "
                       "among multiple stochastic ones...");

    // Same degenerate state as testChoiAsianMixedZeroVariance, but with two
    // stochastic fixings instead of one: that test's 1-deterministic/
    // 1-stochastic combination exercises the single-Black-formula branch
    // (variances.size() == 1); this one exercises the correlation-matrix/
    // BasketOption branch with a deterministic fixing already dropped from
    // the basket -- a different code path that could reintroduce the 0/0
    // correlation the degenerate-state fix exists to avoid, or mis-index the
    // dropped fixing against the surviving ones.

    Date today = Settings::instance().evaluationDate();
    DayCounter dc = Actual365Fixed();
    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qTS = flatRate(today, 0.01, dc);
    auto rTS = flatRate(today, 0.03, dc);
    // zero volatility at the first fixing date, positive and rising afterwards
    auto volTS = ext::make_shared<BlackVarianceCurve>(
        today, std::vector<Date>{today + 30, today + 60, today + 90},
        std::vector<Volatility>{0.0, 0.20, 0.25}, dc);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spot), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(volTS));
    auto engine = ext::make_shared<ChoiAsianEngine>(process);
    auto twEngine = ext::make_shared<TurnbullWakemanAsianEngine>(process);

    std::vector<Date> fixingDates = {today + 30, today + 60, today + 90};
    auto exercise = ext::make_shared<EuropeanExercise>(today + 90);

    for (Option::Type type : {Option::Call, Option::Put}) {
        for (Real strike : {45.0, 90.0, 110.0}) {
            BOOST_TEST_CONTEXT("type: " << type << ", strike: " << strike) {
                auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);
                DiscreteAveragingAsianOption option(Average::Arithmetic, 0.0, 0, fixingDates,
                                                    payoff, exercise);
                option.setPricingEngine(engine);
                DiscreteAveragingAsianOption twOption(Average::Arithmetic, 0.0, 0, fixingDates,
                                                      payoff, exercise);
                twOption.setPricingEngine(twEngine);

                // no closed form here (two correlated stochastic fixings);
                // cross-engine sanity check against Turnbull-Wakeman's
                // moment-matching approximation (same caveat as above)
                QL_CHECK_SMALL(option.NPV() - twOption.NPV(), 0.05);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testChoiAsianNegativeEffectiveStrike) {

    BOOST_TEST_MESSAGE("Testing Choi Asian options with a negative effective strike...");

    Date today = Settings::instance().evaluationDate();
    DayCounter dc = Actual365Fixed();
    auto spot = ext::make_shared<SimpleQuote>(100.0);
    auto qTS = flatRate(today, 0.01, dc);
    auto rTS = flatRate(today, 0.03, dc);
    auto volTS = flatVol(today, 0.25, dc);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spot), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(volTS));
    auto engine = ext::make_shared<ChoiAsianEngine>(process);
    auto twEngine = ext::make_shared<TurnbullWakemanAsianEngine>(process);

    // one realized fixing at 200 with two future fixings: the accrued average
    // 200/3 exceeds the strike 50, so exercise is guaranteed
    std::vector<Date> fixingDates = {today + 30, today + 60};
    auto exercise = ext::make_shared<EuropeanExercise>(today + 60);
    DiscountFactor discount = rTS->discount(exercise->lastDate());
    Real m = Real(1 + fixingDates.size());

    Real expectedAverage = 200.0 / m;
    for (const auto& fd : fixingDates)
        expectedAverage += spot->value() * qTS->discount(fd) / rTS->discount(fd) / m;

    for (Option::Type type : {Option::Call, Option::Put}) {
        BOOST_TEST_CONTEXT("type: " << type) {
            auto payoff = ext::make_shared<PlainVanillaPayoff>(type, 50.0);
            DiscreteAveragingAsianOption option(Average::Arithmetic, 200.0, 1, fixingDates,
                                                payoff, exercise);
            option.setPricingEngine(engine);
            DiscreteAveragingAsianOption twOption(Average::Arithmetic, 200.0, 1, fixingDates,
                                                  payoff, exercise);
            twOption.setPricingEngine(twEngine);

            Real expected = (*payoff)(expectedAverage) * discount;
            QL_CHECK_SMALL(option.NPV() - expected, 1.0e-12);
            // cross-engine consistency: Turnbull-Wakeman prices the same state
            QL_CHECK_SMALL(twOption.NPV() - expected, 1.0e-12);
            Real expectedDelta = 0.0;
            if (type == Option::Call)
                expectedDelta = discount * (expectedAverage - 200.0 / m) / spot->value();
            QL_CHECK_SMALL(option.delta() - expectedDelta, 1.0e-12);
            BOOST_CHECK_EQUAL(option.gamma(), 0.0);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
