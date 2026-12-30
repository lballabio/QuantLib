/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2009 Dimitri Reiswich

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
#include <ql/instruments/compoundoption.hpp>
#include <ql/pricingengines/exotic/analyticcompoundoptionengine.hpp>
#include <ql/instruments/europeanoption.hpp>
#include <ql/math/integrals/simpsonintegral.hpp>
#include <ql/math/solvers1d/brent.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/pricingengines/vanilla/analyticeuropeanengine.hpp>
#include <ql/shared_ptr.hpp>
#include <ql/time/calendars/target.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/termstructures/yield/zerocurve.hpp>
#include <ql/termstructures/volatility/equityfx/blackconstantvol.hpp>
#include <ql/termstructures/volatility/equityfx/blackvariancecurve.hpp>
#include <ql/termstructures/volatility/equityfx/blackvariancesurface.hpp>
#include <ql/utilities/dataformatters.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(CompoundOptionTests)

#undef REPORT_FAILURE
#define REPORT_FAILURE(greekName, payoffM, payoffD, exerciseM,    \
                       exerciseD, s, q, r, today,                 \
                       v, expected, calculated, error, tolerance) \
            BOOST_FAIL(\
               "\nmother option type:   " << payoffM->optionType() << \
               "\ndaughter option type: " << payoffD->optionType() << \
               "\nspot value:           " << s << \
               "\nstrike mother:        " << payoffM->strike() << \
               "\nstrike daughter:      " << payoffD->strike() << \
               "\ndividend yield:       " << io::rate(q) << \
               "\nrisk-free rate:       " << io::rate(r) << \
               "\nreference date:       " << today << \
               "\nmaturity mother:      " << exerciseM->lastDate() << \
               "\nmaturity daughter:    " << exerciseD->lastDate() << \
               "\nvolatility:           " << io::volatility(v) << \
               "\n  expected " << greekName << ": " << expected << \
               "\ncalculated " << greekName << ": " << calculated << \
               "\nerror:                " << error << \
               "\ntolerance:            " << tolerance);

struct CompoundOptionData {
    Option::Type typeMother;
    Option::Type typeDaughter;
    Real strikeMother;
    Real strikeDaughter;
    Real s;        // spot
    Rate q;        // dividend
    Rate r;        // risk-free rate
    Time tMother;  // time to maturity
    Time tDaughter;// time to maturity
    Volatility v;  // volatility
    Real npv;   // expected result
    Real tol;      // tolerance
    Real delta;
    Real gamma;
    Real vega;
    Real theta;
};


BOOST_AUTO_TEST_CASE(testPutCallParity){

    BOOST_TEST_MESSAGE("Testing compound-option put-call parity...");

    // Test Put Call Parity for compound options.
    // Formula taken from: "Foreign Exchange Risk", Wystup, Risk 2002
    // Page 81, Equation 9.5


    CompoundOptionData values[] = {
        // type Mother, typeDaughter, strike Mother, strike Daughter,  spot,    q,    r,    t Mother, t Daughter,  vol
        { Option::Put, Option::Call,  50.0,            520.0   ,      500.0,   0.03, 0.08,  0.25,     0.5,        0.35},
        { Option::Call, Option::Call,  50.0,           520.0   ,      500.0,   0.03, 0.08,  0.25,     0.5,        0.35},
        { Option::Call, Option::Put,  50.0,            520.0   ,      500.0,   0.03, 0.08,  0.25,     0.5,        0.35},
        { Option::Call, Option::Call,  0.05,           1.14   ,      1.20,  0.0, 0.01,  0.5,     2.0,         0.11},
        { Option::Call, Option::Put ,  0.05,           1.14   ,      1.20,  0.0, 0.01,  0.5,     2.0,         0.11},
        { Option::Call, Option::Call,  10.0,           122.0   ,      120.0,    0.06, 0.02,  0.1,     0.7,        0.22},
        { Option::Call, Option::Put,  10.0,           122.0   ,      120.0,     0.06, 0.02,  0.1,     0.7,        0.22},
        { Option::Call, Option::Call,  0.4,           8.2   ,      8.0,     0.05, 0.00,  2.0,     3.0,        0.08},
        { Option::Call, Option::Put,  0.4,           8.2   ,      8.0,  0.05, 0.00,  2.0,     3.0,        0.08},
        { Option::Call, Option::Call,  0.02,           1.6   ,      1.6,    0.013, 0.022,  0.45,     0.5,        0.17},
        { Option::Call, Option::Put,  0.02,           1.6   ,      1.6,     0.013, 0.022,  0.45,     0.5,         0.17},
    };

    Calendar calendar = TARGET();

    DayCounter dc = Actual360();
    Date todaysDate = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(0.0);
    auto rRate = ext::make_shared<SimpleQuote>(0.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    auto vol = ext::make_shared<SimpleQuote>(0.0);

    ext::shared_ptr<YieldTermStructure> rTS(
              new FlatForward(0, NullCalendar(), Handle<Quote>(rRate), dc));

    ext::shared_ptr<YieldTermStructure> qTS(
              new FlatForward(0, NullCalendar(), Handle<Quote>(qRate), dc));

    ext::shared_ptr<BlackVolTermStructure> volTS(
                              new BlackConstantVol(todaysDate, NullCalendar(),
                                                   Handle<Quote>(vol), dc));

    for (auto& value : values) {

        ext::shared_ptr<StrikedTypePayoff> payoffMotherCall(
            new PlainVanillaPayoff(Option::Call, value.strikeMother));

        ext::shared_ptr<StrikedTypePayoff> payoffMotherPut(
            new PlainVanillaPayoff(Option::Put, value.strikeMother));

        ext::shared_ptr<StrikedTypePayoff> payoffDaughter(
            new PlainVanillaPayoff(value.typeDaughter, value.strikeDaughter));

        Date matDateMom = todaysDate + timeToDays(value.tMother);
        Date matDateDaughter = todaysDate + timeToDays(value.tDaughter);

        ext::shared_ptr<Exercise> exerciseCompound(
                                            new EuropeanExercise(matDateMom));
        ext::shared_ptr<Exercise> exerciseDaughter(
                                       new EuropeanExercise(matDateDaughter));

        spot->setValue(value.s);
        qRate->setValue(value.q);
        rRate->setValue(value.r);
        vol->setValue(value.v);

        CompoundOption compoundOptionCall(payoffMotherCall,exerciseCompound,
                                          payoffDaughter, exerciseDaughter);

        CompoundOption compoundOptionPut(payoffMotherPut,exerciseCompound,
                                         payoffDaughter, exerciseDaughter);

        VanillaOption vanillaOption(EuropeanOption(payoffDaughter,
                                                   exerciseDaughter));

        ext::shared_ptr<BlackScholesMertonProcess> stochProcess(
            new BlackScholesMertonProcess(
                      Handle<Quote>(spot),
                      Handle<YieldTermStructure>(qTS),
                      Handle<YieldTermStructure>(rTS),
                      Handle<BlackVolTermStructure>(volTS)));


        ext::shared_ptr<PricingEngine> engineCompound(
                              new AnalyticCompoundOptionEngine(stochProcess));

        ext::shared_ptr<PricingEngine> engineEuropean(
                                     new AnalyticEuropeanEngine(stochProcess));

        compoundOptionCall.setPricingEngine(engineCompound);
        compoundOptionPut.setPricingEngine(engineCompound);
        vanillaOption.setPricingEngine(engineEuropean);

        Real discFact=rTS->discount(matDateMom);
        Real discStrike = value.strikeMother * discFact;

        Real calculated =
            compoundOptionCall.NPV() + discStrike - compoundOptionPut.NPV()
            - vanillaOption.NPV();

        Real expected=0.0;
        Real error=std::abs(calculated-expected);
        Real tolerance=1.0e-8;

        if(error>tolerance){
            REPORT_FAILURE("put call parity", payoffMotherCall, payoffDaughter, exerciseCompound,
                           exerciseDaughter, value.s, value.q, value.r, todaysDate, value.v,
                           value.delta, calculated, error, tolerance);
        }
    }
}

BOOST_AUTO_TEST_CASE(testValues){

    BOOST_TEST_MESSAGE("Testing compound-option values and greeks...");

    CompoundOptionData values[] = {
        // type Mother, typeDaughter, strike Mother, strike Daughter,  spot,    q,    r,    t Mother, t Daughter,  vol,   value,    tol, delta, gamma, vega, theta
        // Tolerance is taken to be pretty high with 1.0e-3, since the price/theta is very sensitive with respect to
        // the implementation of the bivariate normal - which differs in the various implementations.
        // Option Value Taken from Haug 2007, Greeks from www.sitmo.com
        { Option::Put, Option::Call,  50.0,            520.0   ,      500.0,   0.03, 0.08,  0.25,     0.5,        0.35,  21.1965,   1.0e-3, -0.1966,0.0007, -32.1241, -3.3837},
        //*********************************************************
        // Option Values and Greeks taken from www.sitmo.com
        { Option::Call, Option::Call,  50.0,           520.0   ,      500.0,   0.03, 0.08,  0.25,     0.5,        0.35,  17.5945,   1.0e-3,  0.3219,0.0038, 106.5185, -65.1614},
        { Option::Call, Option::Put,  50.0,            520.0   ,      500.0,   0.03, 0.08,  0.25,     0.5,        0.35,  18.7128,   1.0e-3,  -0.2906,0.0036, 103.3856, -46.6982},
        { Option::Put, Option::Put,  50.0,            520.0   ,      500.0,    0.03, 0.08,  0.25,     0.5,        0.35,  15.2601,   1.0e-3,  0.1760,0.0005, -35.2570, -10.1126},
        // type Mother, typeDaughter, strike Mother, strike Daughter,  spot,    q,    r,    t Mother, t Daughter,  vol,   value,    tol, delta, gamma, vega, theta
        { Option::Call, Option::Call,  0.05,           1.14   ,      1.20,  0.0, 0.01,  0.5,     2.0,         0.11,  0.0729,   1.0e-3,  0.6614,2.5762, 0.5812, -0.0297},
        { Option::Call, Option::Put ,  0.05,           1.14   ,      1.20,  0.0, 0.01,  0.5,     2.0,         0.11,  0.0074,   1.0e-3,  -0.1334,1.9681, 0.2933, -0.0155},
        { Option::Put  ,Option::Call,  0.05,           1.14   ,      1.20,  0.0, 0.01,  0.5,     2.0,         0.11,  0.0021,   1.0e-3,  -0.0426,0.7252, -0.0052, -0.0058},
        { Option::Put, Option::Put ,  0.05,           1.14   ,      1.20,   0.0, 0.01,  0.5,     2.0,         0.11,  0.0192,   1.0e-3,  0.1626,0.1171, -0.2931, -0.0028},
        // type Mother, typeDaughter, strike Mother, strike Daughter,  spot,    q,    r,    t Mother, t Daughter,  vol,   value,    tol, delta, gamma, vega, theta
        { Option::Call, Option::Call,  10.0,           122.0   ,      120.0,    0.06, 0.02,  0.1,     0.7,        0.22,  0.4419,   1.0e-3,  0.1049,0.0195, 11.3368, -6.2871},
        { Option::Call, Option::Put,  10.0,           122.0   ,      120.0,     0.06, 0.02,  0.1,     0.7,        0.22,  2.6112,   1.0e-3,  -0.3618,0.0337, 28.4843, -13.4124},
        { Option::Put, Option::Call,  10.0,           122.0   ,      120.0,     0.06, 0.02,  0.1,     0.7,        0.22,  4.1616,   1.0e-3,  -0.3174,0.0024, -26.6403, -2.2720},
        { Option::Put, Option::Put,  10.0,           122.0   ,      120.0,  0.06, 0.02,  0.1,     0.7,        0.22,  1.0914,   1.0e-3,  0.1748,0.0165, -9.4928, -4.8995},
        //*********************************************************
        //*********************************************************
        // Option Values and Greeks taken from mathfinance VBA implementation
        // type Mother, typeDaughter, strike Mother, strike Daughter,  spot,    q,    r,    t Mother, t Daughter,  vol,   value,    tol, delta, gamma, vega, theta
        { Option::Call, Option::Call,  0.4,           8.2   ,      8.0,  0.05, 0.00,  2.0,     3.0,        0.08,  0.0099,   1.0e-3,  0.0285,0.0688, 0.7764, -0.0027},
        { Option::Call, Option::Put,  0.4,           8.2   ,      8.0,   0.05, 0.00,  2.0,     3.0,        0.08,  0.9826,   1.0e-3,  -0.7224,0.2158, 2.7279, -0.3332},
        { Option::Put, Option::Call,  0.4,           8.2   ,      8.0,   0.05, 0.00,  2.0,     3.0,        0.08,  0.3585,   1.0e-3,  -0.0720,-0.0835, -1.5633, -0.0117},
        { Option::Put, Option::Put,  0.4,           8.2   ,      8.0,    0.05, 0.00,  2.0,     3.0,        0.08,  0.0168,   1.0e-3,  0.0378, 0.0635, 0.3882, 0.0021},
        // type Mother, typeDaughter, strike Mother, strike Daughter,  spot,    q,    r,    t Mother, t Daughter,  vol,   value,    tol, delta, gamma, vega, theta
        { Option::Call, Option::Call,  0.02,           1.6   ,      1.6,     0.013, 0.022,  0.45,     0.5,         0.17,  0.0680,   1.0e-3,  0.4937,2.1271, 0.4418, -0.0843},
        { Option::Call, Option::Put,  0.02,           1.6   ,      1.6,  0.013, 0.022,  0.45,     0.5,         0.17,  0.0605,   1.0e-3,  -0.4169,2.0836, 0.4330, -0.0697},
        { Option::Put, Option::Call,  0.02,           1.6   ,      1.6,  0.013, 0.022,  0.45,     0.5,         0.17,  0.0081,   1.0e-3,  -0.0417,0.0761, -0.0045, -0.0020},
        { Option::Put, Option::Put,  0.02,           1.6   ,      1.6,   0.013, 0.022,  0.45,     0.5,         0.17,  0.0078,   1.0e-3,   0.0413,0.0326, -0.0133, -0.0016}
    };

    Calendar calendar = TARGET();

    DayCounter dc = Actual360();
    Date todaysDate = Settings::instance().evaluationDate();

    auto spot = ext::make_shared<SimpleQuote>(0.0);
    auto rRate = ext::make_shared<SimpleQuote>(0.0);
    auto qRate = ext::make_shared<SimpleQuote>(0.0);
    auto vol = ext::make_shared<SimpleQuote>(0.0);

    ext::shared_ptr<YieldTermStructure> rTS(
              new FlatForward(0, NullCalendar(), Handle<Quote>(rRate), dc));

    ext::shared_ptr<YieldTermStructure> qTS(
              new FlatForward(0, NullCalendar(), Handle<Quote>(qRate), dc));

    ext::shared_ptr<BlackVolTermStructure> volTS(
                              new BlackConstantVol(todaysDate, NullCalendar(),
                                                   Handle<Quote>(vol), dc));

    for (auto& value : values) {

        ext::shared_ptr<StrikedTypePayoff> payoffMother(
            new PlainVanillaPayoff(value.typeMother, value.strikeMother));

        ext::shared_ptr<StrikedTypePayoff> payoffDaughter(
            new PlainVanillaPayoff(value.typeDaughter, value.strikeDaughter));

        Date matDateMom = todaysDate + timeToDays(value.tMother);
        Date matDateDaughter = todaysDate + timeToDays(value.tDaughter);

        ext::shared_ptr<Exercise> exerciseMother(
                                            new EuropeanExercise(matDateMom));
        ext::shared_ptr<Exercise> exerciseDaughter(
                                       new EuropeanExercise(matDateDaughter));

        spot->setValue(value.s);
        qRate->setValue(value.q);
        rRate->setValue(value.r);
        vol->setValue(value.v);

        CompoundOption compoundOption(payoffMother,exerciseMother,
                                      payoffDaughter, exerciseDaughter);

        ext::shared_ptr<BlackScholesMertonProcess> stochProcess(
            new BlackScholesMertonProcess(
                      Handle<Quote>(spot),
                      Handle<YieldTermStructure>(qTS),
                      Handle<YieldTermStructure>(rTS),
                      Handle<BlackVolTermStructure>(volTS)));

        ext::shared_ptr<PricingEngine> engineCompound(
                              new AnalyticCompoundOptionEngine(stochProcess));

        compoundOption.setPricingEngine(engineCompound);

        Real calculated = compoundOption.NPV();
        Real error = std::fabs(calculated - value.npv); //-values[i].npv
        Real tolerance = value.tol;

        if (error>tolerance) {
            REPORT_FAILURE("value", payoffMother, payoffDaughter, exerciseMother, exerciseDaughter,
                           value.s, value.q, value.r, todaysDate, value.v, value.npv, calculated,
                           error, tolerance);
        }

        calculated = compoundOption.delta();
        error = std::fabs(calculated - value.delta);
        tolerance = value.tol;

        if (error>tolerance) {
            REPORT_FAILURE("delta", payoffMother, payoffDaughter, exerciseMother, exerciseDaughter,
                           value.s, value.q, value.r, todaysDate, value.v, value.delta, calculated,
                           error, tolerance);
        }

        calculated = compoundOption.gamma();
        error = std::fabs(calculated - value.gamma);
        tolerance = value.tol;

        if (error>tolerance) {
            REPORT_FAILURE("gamma", payoffMother, payoffDaughter, exerciseMother, exerciseDaughter,
                           value.s, value.q, value.r, todaysDate, value.v, value.gamma, calculated,
                           error, tolerance);
        }

        calculated = compoundOption.vega();
        error = std::fabs(calculated - value.vega);
        tolerance = value.tol;

        if (error>tolerance) {
            REPORT_FAILURE("vega", payoffMother, payoffDaughter, exerciseMother, exerciseDaughter,
                           value.s, value.q, value.r, todaysDate, value.v, value.vega, calculated,
                           error, tolerance);
        }

        calculated = compoundOption.theta();
        error = std::fabs(calculated - value.theta);
        tolerance = value.tol;

        if (error>tolerance) {
            REPORT_FAILURE("theta", payoffMother, payoffDaughter, exerciseMother, exerciseDaughter,
                           value.s, value.q, value.r, todaysDate, value.v, value.theta, calculated,
                           error, tolerance);
        }
    }
}

namespace {

    // Integrates the mother payoff over the lognormal spot at the mother
    // maturity, pricing the daughter with Black's formula on the forward
    // discounts and variance to the daughter maturity.
    Real integratedCompoundValue(Option::Type typeMother, Real strikeMother, const Date& mother,
                                 Option::Type typeDaughter, Real strikeDaughter,
                                 const Date& daughter, Real spot,
                                 const YieldTermStructure& qTS, const YieldTermStructure& rTS,
                                 const BlackVolTermStructure& volTS) {
        const DiscountFactor rM = rTS.discount(mother), qM = qTS.discount(mother);
        const DiscountFactor rF = rTS.discount(daughter)/rM, qF = qTS.discount(daughter)/qM;
        const Real variance = volTS.blackVariance(mother, strikeDaughter);
        const Real forwardStdDev =
            std::sqrt(volTS.blackForwardVariance(mother, daughter, strikeDaughter));

        auto exerciseValue = [&](Real z) -> Real {
            Real s = spot*qM/rM * std::exp(z*std::sqrt(variance) - 0.5*variance);
            Real value = blackFormula(typeDaughter, strikeDaughter, s*qF/rF, forwardStdDev, rF);
            return Integer(typeMother)*(value - strikeMother);
        };
        auto integrand = [&](Real z) -> Real {
            return std::max<Real>(exerciseValue(z), 0.0)*NormalDistribution()(z);
        };

        // split at the exercise boundary, where the integrand has a kink
        const Real zMin = -9.0, zMax = 9.0;
        const Real boundary = Brent().solve(exerciseValue, 1.0e-13, 0.0, zMin, zMax);
        SimpsonIntegral integrate(1.0e-11, 1000000);
        return rM*(integrate(integrand, zMin, boundary) + integrate(integrand, boundary, zMax));
    }

}

BOOST_AUTO_TEST_CASE(testNonFlatTermStructures) {

    BOOST_TEST_MESSAGE("Testing compound-option values and greeks on non-flat term structures...");

    const DayCounter dc = Actual365Fixed();
    const Date today = Settings::instance().evaluationDate();
    const Date mother = today + 182, daughter = today + 365;
    const std::vector<Date> dates = {today, mother, daughter};
    const Real strikeDaughter = 100.0, strikeMother = 5.0;

    auto flat = [&](Rate r) -> ext::shared_ptr<YieldTermStructure> {
        return ext::make_shared<FlatForward>(today, r, dc);
    };
    auto sloped = [&](Rate r1, Rate r2) -> ext::shared_ptr<YieldTermStructure> {
        return ext::make_shared<ZeroCurve>(dates, std::vector<Rate>{r1, r1, r2}, dc);
    };
    auto constantVol = ext::make_shared<BlackConstantVol>(today, NullCalendar(), 0.20, dc);
    auto volCurve = ext::make_shared<BlackVarianceCurve>(
        today, std::vector<Date>{mother, daughter}, std::vector<Volatility>{0.15, 0.25}, dc);
    // the mother strike is within the strikes of the surface
    Matrix smile(3, 2);
    smile[0][0] = smile[0][1] = 0.60;
    smile[1][0] = smile[1][1] = 0.20;
    smile[2][0] = smile[2][1] = 0.18;
    auto volSurface = ext::make_shared<BlackVarianceSurface>(
        today, NullCalendar(), std::vector<Date>{mother, daughter},
        std::vector<Real>{1.0, 100.0, 200.0}, smile, dc);

    struct Market {
        std::string name;
        ext::shared_ptr<YieldTermStructure> q, r;
        ext::shared_ptr<BlackVolTermStructure> vol;
    };
    const std::vector<Market> markets = {
        {"flat", flat(0.01), flat(0.04), constantVol},
        {"sloped risk-free rate", flat(0.01), sloped(0.01, 0.06), constantVol},
        {"sloped dividend yield", sloped(0.05, 0.01), flat(0.04), constantVol},
        {"sloped volatility", flat(0.01), flat(0.04), volCurve},
        {"sloped rates and volatility", sloped(0.05, 0.01), sloped(0.01, 0.06), volCurve},
        {"smile", flat(0.01), flat(0.04), volSurface}
    };

    for (const auto& market : markets) {
        auto spot = ext::make_shared<SimpleQuote>(100.0);
        auto process = ext::make_shared<BlackScholesMertonProcess>(
            Handle<Quote>(spot), Handle<YieldTermStructure>(market.q),
            Handle<YieldTermStructure>(market.r), Handle<BlackVolTermStructure>(market.vol));
        auto engine = ext::make_shared<AnalyticCompoundOptionEngine>(process);

        for (auto typeDaughter : {Option::Call, Option::Put}) {
            auto payoffDaughter =
                ext::make_shared<PlainVanillaPayoff>(typeDaughter, strikeDaughter);
            auto exerciseDaughter = ext::make_shared<EuropeanExercise>(daughter);
            auto exerciseMother = ext::make_shared<EuropeanExercise>(mother);

            auto check = [&](const std::string& what, Option::Type typeMother, Real calculated,
                             Real expected, Real tolerance) {
                if (!(std::fabs(calculated - expected) <= tolerance))
                    BOOST_ERROR("failed to reproduce " << what << " with " << market.name
                                << "\n    option:     " << typeMother << " on " << typeDaughter
                                << std::setprecision(10)
                                << "\n    calculated: " << calculated
                                << "\n    expected:   " << expected
                                << "\n    tolerance:  " << tolerance);
            };

            for (auto typeMother : {Option::Call, Option::Put}) {
                CompoundOption option(
                    ext::make_shared<PlainVanillaPayoff>(typeMother, strikeMother),
                    exerciseMother, payoffDaughter, exerciseDaughter);
                option.setPricingEngine(engine);

                auto value = [&](Real s) {
                    return integratedCompoundValue(typeMother, strikeMother, mother, typeDaughter,
                                                   strikeDaughter, daughter, s, *market.q,
                                                   *market.r, *market.vol);
                };
                const Real s = spot->value(), h = 0.05;
                const Real up = value(s + h), mid = value(s), down = value(s - h);

                // limited by the engine's bivariate cumulative normal
                check("value", typeMother, option.NPV(), mid, 5.0e-5);
                check("delta", typeMother, option.delta(), (up - down)/(2*h), 1.0e-5);
                check("gamma", typeMother, option.gamma(), (up - 2*mid + down)/(h*h), 1.0e-5);
            }

            // Call minus put is the daughter option minus the discounted mother strike.
            CompoundOption call(ext::make_shared<PlainVanillaPayoff>(Option::Call, strikeMother),
                                exerciseMother, payoffDaughter, exerciseDaughter);
            CompoundOption put(ext::make_shared<PlainVanillaPayoff>(Option::Put, strikeMother),
                               exerciseMother, payoffDaughter, exerciseDaughter);
            VanillaOption european(payoffDaughter, exerciseDaughter);
            call.setPricingEngine(engine);
            put.setPricingEngine(engine);
            european.setPricingEngine(ext::make_shared<AnalyticEuropeanEngine>(process));

            const Real strikeTheta = strikeMother*market.r->discount(mother)*
                market.r->zeroRate(mother, dc, Continuous, NoFrequency).rate();
            check("vega of call minus put", Option::Call, call.vega() - put.vega(),
                  european.vega(), 1.0e-6);
            check("theta of call minus put", Option::Call, call.theta() - put.theta(),
                  european.theta() - strikeTheta, 1.0e-6);
        }
    }
}

BOOST_AUTO_TEST_CASE(testVegaAndThetaOnNonFlatTermStructures) {

    BOOST_TEST_MESSAGE("Testing compound-option vega and theta on non-flat term structures...");

    // Vega is the sensitivity to a parallel shift of the volatilities to the two
    // maturities; theta keeps the zero rates and volatilities to both of them fixed.
    // Both are per year on the volatility day counter.
    const DayCounter dc = Actual365Fixed(), volDc = Actual360();
    const Date today = Settings::instance().evaluationDate();

    auto makeProcess = [&](Integer days, Volatility shift) {
        const std::vector<Date> dates = {today, today + 182 + days, today + 365 + days};
        return ext::make_shared<BlackScholesMertonProcess>(
            makeQuoteHandle(100.0),
            Handle<YieldTermStructure>(
                ext::make_shared<ZeroCurve>(dates, std::vector<Rate>{0.05, 0.05, 0.01}, dc)),
            Handle<YieldTermStructure>(
                ext::make_shared<ZeroCurve>(dates, std::vector<Rate>{0.01, 0.01, 0.06}, dc)),
            Handle<BlackVolTermStructure>(ext::make_shared<BlackVarianceCurve>(
                today, std::vector<Date>{dates[1], dates[2]},
                std::vector<Volatility>{0.15 + shift, 0.25 + shift}, volDc)));
    };

    for (auto typeMother : {Option::Call, Option::Put})
        for (auto typeDaughter : {Option::Call, Option::Put}) {
            auto integrated = [&](Integer days, Volatility shift) -> Real {
                auto process = makeProcess(days, shift);
                return integratedCompoundValue(typeMother, 5.0, today + 182 + days, typeDaughter,
                                               100.0, today + 365 + days, 100.0,
                                               **process->dividendYield(),
                                               **process->riskFreeRate(),
                                               **process->blackVolatility());
            };
            const Real h = 1.0e-4;
            const Real vega = (integrated(0, h) - integrated(0, -h))/(2*h);
            const Real theta = (integrated(-1, 0.0) - integrated(1, 0.0))*360.0/2;

            CompoundOption option(ext::make_shared<PlainVanillaPayoff>(typeMother, 5.0),
                                  ext::make_shared<EuropeanExercise>(today + 182),
                                  ext::make_shared<PlainVanillaPayoff>(typeDaughter, 100.0),
                                  ext::make_shared<EuropeanExercise>(today + 365));
            option.setPricingEngine(
                ext::make_shared<AnalyticCompoundOptionEngine>(makeProcess(0, 0.0)));

            QL_CHECK_SMALL(option.vega() - vega, 1.0e-3);
            QL_CHECK_SMALL(option.theta() - theta, 1.0e-3);
        }
}

BOOST_AUTO_TEST_CASE(testDayCounters) {

    BOOST_TEST_MESSAGE("Testing that compound-option prices don't depend on the day counters...");

    // the same discount factors and variances, quoted on different day counters
    const Date today = Settings::instance().evaluationDate();
    const DayCounter act365 = Actual365Fixed(), act360 = Actual360();
    const Real scale = 360.0/365.0;

    auto price = [&](const DayCounter& rdc, const DayCounter& qdc, const DayCounter& vdc) {
        const Rate r = 0.06*(rdc == act360 ? Real(scale) : Real(1.0));
        const Rate q = 0.03*(qdc == act360 ? Real(scale) : Real(1.0));
        const Volatility vol = 0.20*(vdc == act360 ? Real(std::sqrt(scale)) : Real(1.0));
        auto process = ext::make_shared<BlackScholesMertonProcess>(
            makeQuoteHandle(100.0),
            Handle<YieldTermStructure>(ext::make_shared<FlatForward>(today, q, qdc)),
            Handle<YieldTermStructure>(ext::make_shared<FlatForward>(today, r, rdc)),
            Handle<BlackVolTermStructure>(
                ext::make_shared<BlackConstantVol>(today, NullCalendar(), vol, vdc)));
        CompoundOption option(ext::make_shared<PlainVanillaPayoff>(Option::Call, 5.0),
                              ext::make_shared<EuropeanExercise>(today + 182),
                              ext::make_shared<PlainVanillaPayoff>(Option::Call, 100.0),
                              ext::make_shared<EuropeanExercise>(today + 365));
        option.setPricingEngine(ext::make_shared<AnalyticCompoundOptionEngine>(process));
        return option.NPV();
    };

    const Real expected = price(act365, act365, act365);
    for (const auto& rdc : {act365, act360})
        for (const auto& qdc : {act365, act360})
            for (const auto& vdc : {act365, act360}) {
                const Real calculated = price(rdc, qdc, vdc);
                if (std::fabs(calculated - expected) > 1.0e-8)
                    BOOST_ERROR("compound-option price depends on the day counters"
                                << std::setprecision(10)
                                << "\n    risk-free rate: " << rdc
                                << "\n    dividend yield: " << qdc
                                << "\n    volatility:     " << vdc
                                << "\n    calculated:     " << calculated
                                << "\n    expected:       " << expected);
            }
}

BOOST_AUTO_TEST_CASE(testZeroVolatility) {

    BOOST_TEST_MESSAGE("Testing compound-option values at zero volatility...");

    const Date today = Settings::instance().evaluationDate();
    const DayCounter dc = Actual365Fixed();
    auto rTS = ext::make_shared<FlatForward>(today, 0.04, dc);
    auto qTS = ext::make_shared<FlatForward>(today, 0.01, dc);
    auto process = ext::make_shared<BlackScholesMertonProcess>(
        makeQuoteHandle(100.0), Handle<YieldTermStructure>(qTS), Handle<YieldTermStructure>(rTS),
        Handle<BlackVolTermStructure>(
            ext::make_shared<BlackConstantVol>(today, NullCalendar(), 0.0, dc)));
    const Date mother = today + 182, daughter = today + 365;

    for (Real strikeMother : {1.0, 5.0})
        for (auto type : {Option::Call, Option::Put}) {
            CompoundOption option(ext::make_shared<PlainVanillaPayoff>(type, strikeMother),
                                  ext::make_shared<EuropeanExercise>(mother),
                                  ext::make_shared<PlainVanillaPayoff>(Option::Call, 100.0),
                                  ext::make_shared<EuropeanExercise>(daughter));
            option.setPricingEngine(ext::make_shared<AnalyticCompoundOptionEngine>(process));

            const Real daughterValue =
                100.0*qTS->discount(daughter) - 100.0*rTS->discount(daughter);
            const Real expected = std::max<Real>(
                Integer(type)*(daughterValue - strikeMother*rTS->discount(mother)), 0.0);
            const Real calculated = option.NPV();
            if (!(std::fabs(calculated - expected) <= 1.0e-10))
                BOOST_ERROR("failed to reproduce compound-option value at zero volatility"
                            << "\n    mother:     " << type << ", strike " << strikeMother
                            << std::setprecision(10)
                            << "\n    calculated: " << calculated
                            << "\n    expected:   " << expected);
        }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
