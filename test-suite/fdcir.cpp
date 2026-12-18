/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
  Copyright (C) 2020 Lew Wei Hao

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
#include <ql/instruments/barrieroption.hpp>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/math/randomnumbers/mt19937uniformrng.hpp>
#include <ql/math/statistics/incrementalstatistics.hpp>
#include <ql/methods/finitedifferences/meshers/fdmmeshercomposite.hpp>
#include <ql/methods/finitedifferences/meshers/uniform1dmesher.hpp>
#include <ql/methods/finitedifferences/operators/fdmcirop.hpp>
#include <ql/methods/finitedifferences/operators/fdmlinearoplayout.hpp>
#include <ql/models/equity/hestonmodel.hpp>
#include <ql/models/shortrate/onefactormodels/coxingersollross.hpp>
#include <ql/pricingengines/barrier/fdhestonbarrierengine.hpp>
#include <ql/pricingengines/vanilla/analyticeuropeanengine.hpp>
#include <ql/pricingengines/vanilla/fdblackscholesvanillaengine.hpp>
#include <ql/pricingengines/vanilla/fdcirvanillaengine.hpp>
#include <ql/processes/coxingersollrossprocess.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/shared_ptr.hpp>
#include <ql/termstructures/volatility/equityfx/blackconstantvol.hpp>
#include <ql/termstructures/volatility/equityfx/localconstantvol.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <cmath>

using namespace QuantLib;
using boost::unit_test_framework::test_suite;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(FdCIRTests)

BOOST_AUTO_TEST_CASE(testFdmCIRConvergence) {
    BOOST_TEST_MESSAGE("Testing FDM CIR convergence...");

    FdmSchemeDesc schemes[] = {
        FdmSchemeDesc::Hundsdorfer(),
        FdmSchemeDesc::ModifiedCraigSneyd(),
        FdmSchemeDesc::ModifiedHundsdorfer(),
        FdmSchemeDesc::CraigSneyd(),
        FdmSchemeDesc::TrBDF2(),
        FdmSchemeDesc::CrankNicolson(),
    };

    // set up dates
    Date today = Date::todaysDate();

    // our options
    Option::Type type(Option::Put);
    Real underlying = 36;
    Real strike = 40;
    Spread dividendYield = 0.00;
    Rate riskFreeRate = 0.06;
    Volatility volatility = 0.20;
    Date maturity = today + 365;
    DayCounter dayCounter = Actual365Fixed();

    ext::shared_ptr<Exercise> europeanExercise(
        new EuropeanExercise(maturity));

    Handle<Quote> underlyingH(
        ext::shared_ptr<Quote>(new SimpleQuote(underlying)));

    Handle<YieldTermStructure> flatTermStructure(
        ext::shared_ptr<YieldTermStructure>(flatRate(today, riskFreeRate, dayCounter)));
    Handle<YieldTermStructure> flatDividendTS(
        ext::shared_ptr<YieldTermStructure>(flatRate(today, dividendYield, dayCounter)));
    Handle<BlackVolTermStructure> flatVolTS(
        ext::shared_ptr<BlackVolTermStructure>(flatVol(today, volatility, dayCounter)));
    ext::shared_ptr<StrikedTypePayoff> payoff(
        new PlainVanillaPayoff(type, strike));
    ext::shared_ptr<BlackScholesMertonProcess> bsmProcess(
        new BlackScholesMertonProcess(underlyingH, flatDividendTS,
                                      flatTermStructure, flatVolTS));

    VanillaOption europeanOption(payoff, europeanExercise);

    Real speed = 1.2188;
    Real cirSigma = 0.02438;
    Real level = 0.0183;
    Real initialRate = 0.06;
    Real rho = 0.00789;
    Real lambda = -0.5726;
    Real newSpeed = speed + (cirSigma*lambda); //1.0792
    Real newLevel = (level * speed)/(speed + (cirSigma*lambda));//// 0.0240

    auto cirProcess = ext::make_shared<CoxIngersollRossProcess>(newSpeed, cirSigma, initialRate, newLevel);

    // Updated from 4.275 after fixing the 2x rate diffusion and mixed-derivative
    // coefficients in FdmCIROp (converged value is ~4.2715 on finer grids).
    Real expected = 4.2734;
    Real tolerance = 0.0003;

    for (const auto& scheme : schemes) {
        ext::shared_ptr<PricingEngine> fdcirengine =
            MakeFdCIRVanillaEngine(cirProcess, bsmProcess, rho).withFdmSchemeDesc(scheme);
        europeanOption.setPricingEngine(fdcirengine);
        Real calculated = europeanOption.NPV();
        if (std::fabs(expected - calculated) > tolerance) {
            BOOST_ERROR("Failed to reproduce expected npv"
                            << "\n    calculated: " << calculated
                            << "\n    expected:   " << expected
                            << "\n    tolerance:  " << tolerance);
        }
    }
}

BOOST_AUTO_TEST_CASE(testFdmCIROpCoefficients) {
    BOOST_TEST_MESSAGE("Testing FDM CIR operator PDE coefficients...");

    const Date today = Settings::instance().evaluationDate();
    const DayCounter dc = Actual365Fixed();

    const Real spot = 100.0;
    const Real strike = 100.0;
    const Rate q = 0.03;
    const Volatility sigmaS = 0.20;
    const Rate r0 = 0.04;
    const Real kappa = 1.2;
    const Real theta = 0.05;
    const Volatility sigmaR = 0.30;
    const Real rho = -0.5;

    auto spotQuote = ext::make_shared<SimpleQuote>(spot);
    Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, r0, dc));
    Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, q, dc));
    Handle<BlackVolTermStructure> volTS(
        ext::make_shared<BlackConstantVol>(today, NullCalendar(), sigmaS, dc));

    auto bsProcess = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spotQuote), qTS, rTS, volTS);
    auto cirProcess = ext::make_shared<CoxIngersollRossProcess>(
        kappa, sigmaR, r0, theta);

    const Size nx = 11;
    const Size nr = 11;
    auto xMesher = ext::make_shared<Uniform1dMesher>(4.0, 5.0, nx);
    auto rMesher = ext::make_shared<Uniform1dMesher>(0.01, 0.11, nr);
    auto mesher = ext::make_shared<FdmMesherComposite>(xMesher, rMesher);

    FdmCIROp op(mesher, cirProcess, bsProcess, rho, strike);
    op.setTime(0.0, 1.0);

    const Size n = mesher->layout()->size();
    Array uX2(n), uR2(n), uXR(n);
    for (const auto& iter : *mesher->layout()) {
        const Size idx = iter.index();
        const Real x = mesher->location(iter, 0);
        const Real r = mesher->location(iter, 1);
        uX2[idx] = x * x;
        uR2[idx] = r * r;
        uXR[idx] = x * r;
    }

    const Array resX2 = op.apply(uX2);
    const Array resR2 = op.apply(uR2);
    const Array resXR = op.apply(uXR);
    const Array resDir0 = op.apply_direction(0, uX2);
    const Array resDir1 = op.apply_direction(1, uR2);
    const Array resMixed = op.apply_mixed(uXR);

    const Real tol = 1e-12;
    for (const auto& iter : *mesher->layout()) {
        const Size ix = iter.coordinates()[0];
        const Size ir = iter.coordinates()[1];
        if (ix == 0 || ix == nx - 1 || ir == 0 || ir == nr - 1)
            continue;

        const Size idx = iter.index();
        const Real x = mesher->location(iter, 0);
        const Real r = mesher->location(iter, 1);

        // V = x^2: (r - q - 0.5*sigmaS^2)*2x + 0.5*sigmaS^2*2 - r*x^2
        const Real expectedX2 =
            (r - q - 0.5 * sigmaS * sigmaS) * 2.0 * x + sigmaS * sigmaS - r * x * x;
        QL_CHECK_SMALL(Real(resX2[idx] - expectedX2), tol);
        QL_CHECK_SMALL(Real(resDir0[idx] - (expectedX2 + 0.5 * r * x * x)), tol);

        // V = r^2: kappa*(theta - r)*2r + 0.5*sigmaR^2*r*2 - r*r^2
        const Real expectedR2 =
            kappa * (theta - r) * 2.0 * r + sigmaR * sigmaR * r - r * r * r;
        QL_CHECK_SMALL(Real(resR2[idx] - expectedR2), tol);
        QL_CHECK_SMALL(Real(resDir1[idx] - (expectedR2 + 0.5 * r * r * r)), tol);

        // V = x*r: (r - q - 0.5*sigmaS^2)*r + kappa*(theta - r)*x
        //          + rho*sigmaS*sigmaR*sqrt(r) - r*x*r
        const Real expectedMixed = rho * sigmaS * sigmaR * std::sqrt(r);
        const Real expectedXR =
            (r - q - 0.5 * sigmaS * sigmaS) * r + kappa * (theta - r) * x +
            expectedMixed - r * x * r;
        QL_CHECK_SMALL(Real(resMixed[idx] - expectedMixed), tol);
        QL_CHECK_SMALL(Real(resXR[idx] - expectedXR), tol);
    }
}

BOOST_AUTO_TEST_CASE(testFdmCIRWithCorrelationAndVolatility) {
    BOOST_TEST_MESSAGE(
        "Testing FDM CIR pricing with high rate volatility and correlation...");

    const Date today = Settings::instance().evaluationDate();
    const DayCounter dc = Actual365Fixed();
    const Date maturityDate = today + 2 * Years;
    const Time T = dc.yearFraction(today, maturityDate);

    const Real spot = 100.0;
    const Real strike = 100.0;
    const Rate q = 0.02;
    const Volatility sigmaS = 0.25;
    const Rate r0 = 0.04;
    const Real kappa = 1.2;
    const Real theta = 0.05;
    const Volatility sigmaR = 0.30;

    auto spotQuote = ext::make_shared<SimpleQuote>(spot);
    Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, r0, dc));
    Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, q, dc));
    Handle<BlackVolTermStructure> volTS(
        ext::make_shared<BlackConstantVol>(today, NullCalendar(), sigmaS, dc));

    auto bsProcess = ext::make_shared<BlackScholesMertonProcess>(
        Handle<Quote>(spotQuote), qTS, rTS, volTS);
    auto cirProcess = ext::make_shared<CoxIngersollRossProcess>(
        kappa, sigmaR, r0, theta);
    CoxIngersollRoss cirModel(r0, theta, kappa, sigmaR, false);
    const DiscountFactor cirDf = cirModel.discountBond(0.0, T, r0);

    auto exercise = ext::make_shared<EuropeanExercise>(maturityDate);
    auto putPayoff = ext::make_shared<PlainVanillaPayoff>(Option::Put, strike);
    auto callPayoff = ext::make_shared<PlainVanillaPayoff>(Option::Call, strike);

    const std::vector<Real> rhos = {-0.6, 0.0, 0.6};
    const Size nSteps = 200;
    const Real dt = T / nSteps;
    const Real sqrtDt = std::sqrt(dt);
    const Size nPairs = 25000;

    for (Real rho : rhos) {
        VanillaOption putOption(putPayoff, exercise);
        putOption.setPricingEngine(
            MakeFdCIRVanillaEngine(cirProcess, bsProcess, rho)
                .withTGrid(100)
                .withXGrid(150)
                .withRGrid(60));
        const Real fdmPut = putOption.NPV();

        VanillaOption callOption(callPayoff, exercise);
        callOption.setPricingEngine(
            MakeFdCIRVanillaEngine(cirProcess, bsProcess, rho)
                .withTGrid(100)
                .withXGrid(150)
                .withRGrid(60));
        const Real fdmCall = callOption.NPV();

        // Check put-call parity against exact analytical CIR discount bond
        const Real parityDiff =
            (fdmCall - fdmPut) - (spot * std::exp(-q * T) - strike * cirDf);
        QL_CHECK_SMALL(parityDiff, 1e-2);

        // Compare against Monte Carlo simulation of the joint SDE
        MersenneTwisterUniformRng rng(42UL);
        InverseCumulativeNormal invNorm;
        IncrementalStatistics mcStats;
        const Real rhoComp = std::sqrt(1.0 - rho * rho);

        for (Size p = 0; p < nPairs; ++p) {
            Real xPlus = std::log(spot), xMinus = xPlus;
            Real rPlus = r0, rMinus = r0;
            Real intRPlus = 0.0, intRMinus = 0.0;

            for (Size step = 0; step < nSteps; ++step) {
                const Real z1 = invNorm(rng.nextReal());
                const Real z2 = invNorm(rng.nextReal());
                const Real wS = rho * z1 + rhoComp * z2;

                const Real rNextPlus = cirProcess->evolve(step * dt, rPlus, dt, z1);
                const Real rMidPlus = 0.5 * (rPlus + rNextPlus);
                intRPlus += rMidPlus * dt;
                xPlus += (rMidPlus - q - 0.5 * sigmaS * sigmaS) * dt +
                         sigmaS * sqrtDt * wS;
                rPlus = rNextPlus;

                const Real rNextMinus = cirProcess->evolve(step * dt, rMinus, dt, -z1);
                const Real rMidMinus = 0.5 * (rMinus + rNextMinus);
                intRMinus += rMidMinus * dt;
                xMinus += (rMidMinus - q - 0.5 * sigmaS * sigmaS) * dt -
                          sigmaS * sqrtDt * wS;
                rMinus = rNextMinus;
            }

            const Real payoffPlus =
                std::exp(-intRPlus) * std::max<Real>(strike - std::exp(xPlus), 0.0);
            const Real payoffMinus =
                std::exp(-intRMinus) * std::max<Real>(strike - std::exp(xMinus), 0.0);
            mcStats.add(0.5 * (payoffPlus + payoffMinus));
        }

        const Real mcPut = mcStats.mean();
        const Real mcError = mcStats.errorEstimate();
        QL_CHECK_SMALL(Real(fdmPut - mcPut), std::max<Real>(4.0 * mcError, 0.08));
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()

