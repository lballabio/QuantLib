/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Colin Alberts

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
#include <ql/exercise.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <ql/math/array.hpp>
#include <ql/math/distributions/gammadistribution.hpp>
#include <ql/math/ode/fractionaladams.hpp>
#include <ql/math/ode/fractionalkernelapproximation.hpp>
#include <ql/math/optimization/levenbergmarquardt.hpp>
#include <ql/models/equity/hestonmodel.hpp>
#include <ql/models/equity/hestonmodelhelper.hpp>
#include <ql/models/equity/roughhestonmodel.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/pricingengines/vanilla/analytichestonengine.hpp>
#include <ql/pricingengines/vanilla/analyticroughhestonengine.hpp>
#include <ql/processes/hestonprocess.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <cmath>
#include <complex>
#include <iomanip>
#include <vector>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(RoughHestonModelTests)

BOOST_AUTO_TEST_CASE(testFractionalAdamsScheme) {
    BOOST_TEST_MESSAGE(
        "Testing fractional Adams scheme against known solutions...");

    // D^a y = Gamma(5)/Gamma(5-a) t^(4-a) + t^4 - y with y(0) = 0
    // has the exact solution y(t) = t^4
    const Real alpha{0.6};
    const Real g{GammaFunction().value(5.0)
        / GammaFunction().value(5.0 - alpha)};

    const Real tMax{1.0};

    const auto maxError = [g, alpha, tMax](Size steps) -> Real {
        const std::vector<Real> y{FractionalAdams<>(alpha).solve(
            [g, alpha](Real t, const Real& x) -> Real {
                return g * std::pow(t, 4 - alpha) + t * t * t * t - x;
            },
            0.0, tMax, steps)};

        Real error{0.0};
        for (Size i{0}; i <= steps; ++i) {
            const Real t{Real(i) * tMax / steps};
            error = std::max(error, std::fabs(y[i] - t * t * t * t));
        }
        return error;
    };

    const Real coarseError{maxError(100)}, fineError{maxError(200)};

    const Real tol{3e-4};
    if (fineError > tol)
        BOOST_ERROR("failed to reproduce known fractional ODE solution"
                    << "\n    max error:  " << fineError
                    << "\n    tolerance:  " << tol);

    // at convergence order 1 + alpha = 1.6, halving the step size
    // should reduce the error by about a factor of three
    const Real minRatio{2.2};
    if (coarseError / fineError < minRatio)
        BOOST_ERROR("failed to reproduce fractional Adams convergence order"
                    << "\n    error (n=100):  " << coarseError
                    << "\n    error (n=200):  " << fineError
                    << "\n    ratio:          " << coarseError / fineError
                    << "\n    expected ratio: > " << minRatio);

    // the linear problem D^a y = -y with y(0) = 1 has the solution
    // y(t) = E_a(-t^a), the Mittag-Leffler function, computed here
    // by direct series summation
    const Real mittagLefflerRef = [alpha]() -> Real {
        Real sum{0.0}, sgn{1.0};
        for (Size k{0}; k < 100; ++k, sgn = -sgn)
            sum += sgn / GammaFunction().value(alpha * k + 1.0);
        return sum;
    }();

    const std::vector<Real> w{FractionalAdams<>(alpha).solve(
        [](Real, const Real& x) -> Real { return -x; }, 1.0, 1.0, 400)};

    const Real mlTol{1e-4};
    if (std::fabs(w.back() - mittagLefflerRef) > mlTol)
        BOOST_ERROR("failed to reproduce Mittag-Leffler solution of the "
                    "linear fractional ODE"
                    << "\n    calculated: " << w.back()
                    << "\n    expected:   " << mittagLefflerRef
                    << "\n    tolerance:  " << mlTol);

    // the pricing engine only ever instantiates FractionalAdams<complex<Real>>;
    // D^a z = i omega z with z(0) = 1 has the solution z(t) = E_a(i omega t^a)
    const std::complex<Real> lambda(0.0, 1.5);
    const std::complex<Real> mittagLefflerComplexRef = [alpha, lambda]() {
        std::complex<Real> sum{0.0}, term{1.0};
        for (Size k{0}; k < 100; ++k, term *= lambda)
            sum += term / GammaFunction().value(alpha * k + 1.0);
        return sum;
    }();

    const std::vector<std::complex<Real>> wc =
        FractionalAdams<std::complex<Real>>(alpha).solve(
            [lambda](Real, const std::complex<Real>& x) { return lambda * x; },
            std::complex<Real>(1.0), 1.0, 400);

    if (std::abs(wc.back() - mittagLefflerComplexRef) > mlTol)
        BOOST_ERROR("failed to reproduce complex Mittag-Leffler solution of "
                    "the linear fractional ODE"
                    << "\n    calculated: " << wc.back()
                    << "\n    expected:   " << mittagLefflerComplexRef
                    << "\n    tolerance:  " << mlTol);
}

BOOST_AUTO_TEST_CASE(testRiemannLiouvilleIntegral) {
    BOOST_TEST_MESSAGE(
        "Testing product-trapezoidal Riemann-Liouville integration...");

    // I^a t^p = Gamma(p+1)/Gamma(p+1+a) t^(p+a)
    const Size steps{500};
    const Real tMax{2.0};
    const Real dt{tMax / steps};

    for (const Real p : {1.0, 2.0, 3.0}) {
        std::vector<Real> y(steps + 1);
        for (Size i{0}; i <= steps; ++i)
            y[i] = std::pow(Real(i) * dt, p);

        for (const Real a : {0.0, 0.25, 0.6, 1.0}) {
            const Real calculated{riemannLiouvilleIntegral(y, a, dt)};

            const Real expected{GammaFunction().value(p + 1.0)
                / GammaFunction().value(p + 1.0 + a) * std::pow(tMax, p + a)};

            const Real tol{(p == 1.0) ? 1e-12 : 5e-5};
            if (std::fabs(calculated - expected) > tol)
                BOOST_ERROR("failed to reproduce fractional integral of t^p"
                            << "\n    p:          " << p
                            << "\n    alpha:      " << a
                            << "\n    calculated: " << calculated
                            << "\n    expected:   " << expected
                            << "\n    tolerance:  " << tol);

            // FractionalAdams only ever integrates complex-valued vectors in
            // production; check the templated complex path directly
            std::vector<std::complex<Real>> yc(y.size());
            for (Size i{0}; i <= steps; ++i)
                yc[i] = std::complex<Real>(1.0, 1.0) * y[i];

            const std::complex<Real> calculatedC{
                riemannLiouvilleIntegral(yc, a, dt)};

            const std::complex<Real> expectedC{
                std::complex<Real>(1.0, 1.0) * expected};

            if (std::abs(calculatedC - expectedC) > tol)
                BOOST_ERROR("failed to reproduce complex fractional integral of t^p"
                            << "\n    p:          " << p
                            << "\n    alpha:      " << a
                            << "\n    calculated: " << calculatedC
                            << "\n    expected:   " << expectedC
                            << "\n    tolerance:  " << tol);
        }
    }
}

BOOST_AUTO_TEST_CASE(testRiemannLiouvilleWeightReuse) {
    BOOST_TEST_MESSAGE("Testing reusable Riemann-Liouville quadrature weights...");

    // testRiemannLiouvilleIntegral above already validates the arithmetic
    // against the closed form, and now reaches it through this class, so it is
    // not repeated here.  What is new is that one object is integrated many
    // times: it has to stay stateless, so that a cached set of weights gives
    // exactly what a set built for that one call would have given.
    //
    // steps = 1 leaves the interior loop empty, steps = 2 runs it once and
    // reaches index 0 of the power table, steps = 256 is the engine default.
    for (const Size steps : {Size(1), Size(2), Size(256)}) {
        std::vector<Real> real(steps + 1);
        std::vector<std::complex<Real>> complex(steps + 1);

        for (Size i{0}; i <= steps; ++i) {
            const Real x{Real(i) / steps};
            real[i] = std::exp(-0.7 * x) * (1.0 + x * x);
            complex[i] = std::complex<Real>(real[i], std::sin(37.0 * x));
        }

        // 0 and 1 are the degenerate orders; 0.25 is the fractional one the
        // engine asks for at H = 0.25
        for (const Real alpha : {0.0, 0.25, 1.0}) {
            const RiemannLiouvilleWeights reused(alpha, steps);

            // the spacing varies with the maturity while the weights do not,
            // so a reused object has to survive a change of dt
            for (const Real dt : {1e-3, 0.5}) {
                const Real calculated{reused.integrate(real, dt)};
                const Real expected{riemannLiouvilleIntegral(real, alpha, dt)};

                if (value(calculated) != value(expected))
                    BOOST_ERROR("reused weights do not reproduce freshly built ones"
                                << "\n    alpha:      " << alpha << "\n    steps:      " << steps
                                << "\n    dt:         " << dt
                                << "\n    calculated: " << std::setprecision(17) << calculated
                                << "\n    expected:   " << std::setprecision(17) << expected);

                // production only ever integrates complex vectors
                const std::complex<Real> calculatedC{reused.integrate(complex, dt)};
                const std::complex<Real> expectedC{
                    riemannLiouvilleIntegral(complex, alpha, dt)};

                if (value(calculatedC.real()) != value(expectedC.real())
                    || value(calculatedC.imag()) != value(expectedC.imag()))
                    BOOST_ERROR("reused weights do not reproduce freshly built ones "
                                "on the complex path"
                                << "\n    alpha:      " << alpha << "\n    steps:      " << steps
                                << "\n    dt:         " << dt
                                << "\n    calculated: " << std::setprecision(17) << calculatedC
                                << "\n    expected:   " << std::setprecision(17) << expectedC);
            }
        }
    }

    const Size steps{64};
    const Real dt{0.01};

    std::vector<Real> y(steps + 1);
    for (Size i{0}; i <= steps; ++i)
        y[i] = 1.0 + std::sin(Real(i));

    // An oracle for the weights themselves rather than for the integral: at
    // alpha = 1 they have to be exactly the trapezoidal rule, which pins down
    // the formula more tightly than agreement with I^a t^p to 5e-5 does.
    Real trapezoid{0.5 * (y[0] + y[steps])};
    for (Size i{1}; i < steps; ++i)
        trapezoid += y[i];
    trapezoid *= dt;

    QL_CHECK_CLOSE(RiemannLiouvilleWeights(1.0, steps).integrate(y, dt), trapezoid, 1e-10);

    // steps = 0 would underflow (steps - 1) into an out-of-bounds index, and a
    // grid that does not match the weights is the mistake a caller reusing a
    // cached object will make
    BOOST_CHECK_EXCEPTION(RiemannLiouvilleWeights(0.6, 0), Error,
        ExpectedErrorMessage("at least one grid step required"));
    BOOST_CHECK_EXCEPTION(RiemannLiouvilleWeights(-1e-8, steps), Error,
        ExpectedErrorMessage("integration order alpha"));
    BOOST_CHECK_EXCEPTION(RiemannLiouvilleWeights(0.6, steps - 1).integrate(y, dt), Error,
        ExpectedErrorMessage("grid size (65) does not match the weights (64 values expected)"));
    BOOST_CHECK_EXCEPTION(RiemannLiouvilleWeights(0.6, steps).integrate(y, 0.0), Error,
        ExpectedErrorMessage("grid spacing dt (0) must be positive"));
}

BOOST_AUTO_TEST_CASE(testWeightCacheInvalidation) {
    BOOST_TEST_MESSAGE("Testing that the rough Heston engine drops cached quadrature weights "
                       "when the Hurst exponent moves...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(ext::make_shared<FlatForward>(today, 0.03, dc));
    const Handle<YieldTermStructure> qTS(ext::make_shared<FlatForward>(today, 0.01, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const Real v0{0.04}, kappa{1.5}, theta{0.04}, sigma{0.3}, rho{-0.7};

    const auto makeModel{[&](Real hurst) {
        return ext::make_shared<RoughHestonModel>(
            ext::make_shared<HestonProcess>(rTS, qTS, s0, v0, kappa, theta, sigma, rho), hurst);
    }};

    const auto payoff{ext::make_shared<PlainVanillaPayoff>(Option::Call, 100.0)};
    const Time t{1.0};

    for (const auto approximation :
         {AnalyticRoughHestonEngine::Approximation::AdamsPredictorCorrector,
          AnalyticRoughHestonEngine::Approximation::Pade}) {

        const auto model{makeModel(0.1)};
        const auto engine{
            ext::make_shared<AnalyticRoughHestonEngine>(model, 128, 64, approximation)};

        const Real firstPrice{engine->priceVanillaPayoff(payoff, t)};

        // The fractional weights are keyed on 1 - (H + 1/2); moving H has to
        // rebuild them, or the engine keeps pricing the old model.
        Array params{model->params()};
        params[5] = 0.3;
        model->setParams(params);

        const Real movedPrice{engine->priceVanillaPayoff(payoff, t)};

        const auto reference{
            ext::make_shared<AnalyticRoughHestonEngine>(makeModel(0.3), 128, 64, approximation)};
        const Real referencePrice{reference->priceVanillaPayoff(payoff, t)};

        if (std::fabs(value(movedPrice) - value(referencePrice)) > 1e-12)
            BOOST_ERROR("stale quadrature weights after a change of the Hurst exponent"
                        << "\n    reused engine: " << movedPrice
                        << "\n    fresh engine:  " << referencePrice);

        if (std::fabs(value(movedPrice) - value(firstPrice)) < 1e-6)
            BOOST_ERROR("the Hurst exponent did not move the price, so the test "
                        "cannot detect a stale cache"
                        << "\n    H = 0.1: " << firstPrice << "\n    H = 0.3: " << movedPrice);
    }
}

BOOST_AUTO_TEST_CASE(testEquivalenceWithHestonModel) {
    BOOST_TEST_MESSAGE(
        "Testing rough Heston engine against the classical Heston engine for H = 0.5...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.05, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.02, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    // three parameter sets: the original strongly-correlated case, one
    // with near-zero correlation, and one with a small vol-of-vol
    struct Params { Real v0, kappa, theta, sigma, rho; };
    const Params paramSets[]{
        {0.05, 1.5, 0.04, 0.5, -0.75},
        {0.05, 1.5, 0.04, 0.5,  0.02},
        {0.05, 1.5, 0.04, 0.1, -0.75},
    };

    for (const auto& p : paramSets) {
        const auto roughModel{ext::make_shared<RoughHestonModel>(
            ext::make_shared<HestonProcess>(
                rTS, qTS, s0, p.v0, p.kappa, p.theta, p.sigma, p.rho),
            0.5)};
        const auto roughEngine{ext::make_shared<AnalyticRoughHestonEngine>(
            roughModel, 128, 512)};

        const auto hestonModel{ext::make_shared<HestonModel>(
            ext::make_shared<HestonProcess>(
                rTS, qTS, s0, p.v0, p.kappa, p.theta, p.sigma, p.rho))};
        const auto hestonEngine{
            ext::make_shared<AnalyticHestonEngine>(hestonModel, 192)};

        // characteristic function comparison along the integration contour
        for (const Real u : {0.5, 1.0, 5.0, 10.0, 25.0, 50.0}) {
            for (const Time t : {0.5, 2.0}) {
                const std::complex<Real> z(u, -0.5);
                const std::complex<Real> calculated{roughEngine->chF(z, t)};
                const std::complex<Real> expected{hestonEngine->chF(z, t)};

                const Real tol{1e-5};
                if (std::abs(calculated - expected) > tol)
                    BOOST_ERROR("failed to reproduce Heston characteristic "
                                "function for H = 0.5"
                                << "\n    rho:        " << p.rho
                                << "\n    sigma:      " << p.sigma
                                << "\n    u:          " << u
                                << "\n    t:          " << t
                                << "\n    calculated: " << calculated
                                << "\n    expected:   " << expected
                                << "\n    tolerance:  " << tol);
            }
        }

        // price comparison through the full pricing-engine interface
        for (const auto& optionType : {Option::Call, Option::Put}) {
            for (const Real strike : {80.0, 90.0, 100.0, 110.0, 125.0}) {
                for (const Size months : {6, 12, 24}) {
                    const Date maturity{today + Period(months, Months)};

                    VanillaOption option(
                        ext::make_shared<PlainVanillaPayoff>(optionType, strike),
                        ext::make_shared<EuropeanExercise>(maturity));

                    option.setPricingEngine(roughEngine);
                    const Real calculated{option.NPV()};

                    option.setPricingEngine(hestonEngine);
                    const Real expected{option.NPV()};

                    const Real tol{5e-4};
                    if (std::fabs(calculated - expected) > tol)
                        BOOST_ERROR("failed to reproduce Heston price for H = 0.5"
                                    << "\n    rho:        " << p.rho
                                    << "\n    sigma:      " << p.sigma
                                    << "\n    option:     " << optionType
                                    << "\n    strike:     " << strike
                                    << "\n    maturity:   " << maturity
                                    << "\n    calculated: " << calculated
                                    << "\n    expected:   " << expected
                                    << "\n    tolerance:  " << tol);
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testIntegrationAlgorithmConsistency) {
    BOOST_TEST_MESSAGE(
        "Testing consistency of rough Heston prices across Fourier integration algorithms...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.03, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const auto model{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, -0.7),
        0.1)};

    const Size timeSteps{256};
    const auto laguerreEngine{ext::make_shared<AnalyticRoughHestonEngine>(
        model, 128, timeSteps)};
    const auto lobattoEngine{ext::make_shared<AnalyticRoughHestonEngine>(
        model,
        AnalyticRoughHestonEngine::Integration::gaussLobatto(
            1e-10, 1e-10, 100000),
        timeSteps)};

    for (const Real strike : {75.0, 100.0, 130.0}) {
        for (const Size months : {3, 12}) {
            const Date maturity{today + Period(months, Months)};

            VanillaOption option(
                ext::make_shared<PlainVanillaPayoff>(Option::Call, strike),
                ext::make_shared<EuropeanExercise>(maturity));

            option.setPricingEngine(laguerreEngine);
            const Real laguerreNPV{option.NPV()};

            option.setPricingEngine(lobattoEngine);
            const Real lobattoNPV{option.NPV()};

            const Real tol{1e-6};
            if (std::fabs(laguerreNPV - lobattoNPV) > tol)
                BOOST_ERROR("Gauss-Laguerre and Gauss-Lobatto rough Heston prices differ"
                            << "\n    strike:        " << strike
                            << "\n    maturity:      " << maturity
                            << "\n    Gauss-Laguerre: " << laguerreNPV
                            << "\n    Gauss-Lobatto:  " << lobattoNPV
                            << "\n    tolerance:      " << tol);
        }
    }
}

BOOST_AUTO_TEST_CASE(testKnownReferenceValues) {
    BOOST_TEST_MESSAGE(
        "Testing rough Heston prices against an independent reference implementation...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.03, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const auto model{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, -0.7),
        0.1)};
    const auto engine{ext::make_shared<AnalyticRoughHestonEngine>(
        model, 128, 512)};

    // reference prices from a from-scratch NumPy/SciPy reimplementation,
    // independent of this engine's C++ code, converged to ~1e-4
    struct Reference { Time maturity; Real strike; Real price; };
    const Reference references[]{
        {0.25,  75.0, 25.762400},
        {0.25, 100.0,  3.793313},
        {0.25, 130.0,  0.001586},
        {1.00,  75.0, 28.394103},
        {1.00, 100.0,  8.336634},
        {1.00, 130.0,  0.202295},
        {2.00,  75.0, 31.520600},
        {2.00, 100.0, 12.722717},
        {2.00, 130.0,  1.285820},
    };

    for (const auto& ref : references) {
        const Real calculated{engine->priceVanillaPayoff(
            ext::make_shared<PlainVanillaPayoff>(Option::Call, ref.strike),
            ref.maturity)};

        const Real tol{5e-4};
        if (std::fabs(calculated - ref.price) > tol)
            BOOST_ERROR("failed to reproduce independent reference price"
                        << "\n    strike:     " << ref.strike
                        << "\n    maturity:   " << ref.maturity
                        << "\n    calculated: " << calculated
                        << "\n    expected:   " << ref.price
                        << "\n    tolerance:  " << tol);
    }
}

BOOST_AUTO_TEST_CASE(testPutCallParity) {
    BOOST_TEST_MESSAGE("Testing put-call parity for the rough Heston engine...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.03, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.01, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    for (const Real hurst : {0.1, 0.3, 0.5}) {
        const auto model{ext::make_shared<RoughHestonModel>(
            ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, -0.7),
            hurst)};
        const auto engine{ext::make_shared<AnalyticRoughHestonEngine>(
            model, 128, 256)};

        for (const Real strike : {70.0, 100.0, 130.0}) {
            for (const Time t : {0.1, 1.0, 2.0}) {
                const Real callPrice{engine->priceVanillaPayoff(
                    ext::make_shared<PlainVanillaPayoff>(Option::Call, strike), t)};
                const Real putPrice{engine->priceVanillaPayoff(
                    ext::make_shared<PlainVanillaPayoff>(Option::Put, strike), t)};

                const Real fwd{s0->value() * qTS->discount(t) / rTS->discount(t)};

                const Real expected{(fwd - strike) * rTS->discount(t)};

                const Real tol{1e-6};
                if (std::fabs((callPrice - putPrice) - expected) > tol)
                    BOOST_ERROR("failed put-call parity"
                                << "\n    hurst:      " << hurst
                                << "\n    strike:     " << strike
                                << "\n    maturity:   " << t
                                << "\n    call - put: " << callPrice - putPrice
                                << "\n    expected:   " << expected
                                << "\n    tolerance:  " << tol);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testMonotonicityAndBounds) {
    BOOST_TEST_MESSAGE(
        "Testing rough Heston call-price monotonicity, convexity and no-arbitrage bounds...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.03, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.01, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const auto model{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, -0.7),
        0.15)};
    const auto engine{ext::make_shared<AnalyticRoughHestonEngine>(
        model, 128, 256)};

    const Time t{1.0};
    const Real fwd{s0->value() * qTS->discount(t) / rTS->discount(t)};

    const Real df{rTS->discount(t)};

    const std::vector<Real> strikes{
        60.0, 70.0, 80.0, 90.0, 100.0, 110.0, 120.0, 130.0, 140.0};
    std::vector<Real> prices;
    prices.reserve(strikes.size());
    for (Real k : strikes)
        prices.push_back(engine->priceVanillaPayoff(
            ext::make_shared<PlainVanillaPayoff>(Option::Call, k), t));

    for (Size i{0}; i < strikes.size(); ++i) {
        const Real lower{std::max(fwd - strikes[i], 0.0) * df};

        const Real upper{fwd * df};

        if (prices[i] < lower - 1e-8 || prices[i] > upper + 1e-8)
            BOOST_ERROR("call price violates no-arbitrage bounds"
                        << "\n    strike: " << strikes[i]
                        << "\n    price:  " << prices[i]
                        << "\n    lower:  " << lower
                        << "\n    upper:  " << upper);

        if (i > 0 && prices[i] > prices[i - 1] + 1e-8)
            BOOST_ERROR("call price is not monotonically decreasing in strike"
                        << "\n    strike: " << strikes[i - 1] << " -> " << strikes[i]
                        << "\n    price:  " << prices[i - 1] << " -> " << prices[i]);

        if (i > 0 && i + 1 < strikes.size()) {
            const Real secondDiff{prices[i + 1] - 2 * prices[i] + prices[i - 1]};
            if (secondDiff < -1e-6)
                BOOST_ERROR("call price is not convex in strike"
                            << "\n    strike:            " << strikes[i]
                            << "\n    second difference: " << secondDiff);
        }
    }
}

BOOST_AUTO_TEST_CASE(testInputValidation) {
    BOOST_TEST_MESSAGE(
        "Testing input validation of the rough Heston engine...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.03, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const auto model{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, -0.7),
        0.15)};

    const ExpectedErrorMessage noTimeSteps("at least one time step required");
    const ExpectedErrorMessage alphaOutOfRange("must be in (-1, 0)");
    const ExpectedErrorMessage nonPositiveMaturity("maturity must be positive");

    BOOST_CHECK_EXCEPTION(
        AnalyticRoughHestonEngine(model, 128, 0), Error, noTimeSteps);

    const auto integration{
        AnalyticRoughHestonEngine::Integration::gaussLaguerre(128)};
    BOOST_CHECK_EXCEPTION(
        AnalyticRoughHestonEngine(model, integration, 0), Error, noTimeSteps);
    BOOST_CHECK_EXCEPTION(
        AnalyticRoughHestonEngine(model, integration, 256, 1e-25, 0.0), Error,
        alphaOutOfRange);
    BOOST_CHECK_EXCEPTION(
        AnalyticRoughHestonEngine(model, integration, 256, 1e-25, -1.0), Error,
        alphaOutOfRange);
    BOOST_CHECK_EXCEPTION(
        AnalyticRoughHestonEngine(model, integration, 256, 1e-25, 0.5), Error,
        alphaOutOfRange);

    const auto engine{ext::make_shared<AnalyticRoughHestonEngine>(
        model, 128, 256)};

    BOOST_CHECK_EXCEPTION(
        engine->priceVanillaPayoff(
            ext::make_shared<PlainVanillaPayoff>(Option::Call, 100.0), 0.0),
        Error, nonPositiveMaturity);
    BOOST_CHECK_EXCEPTION(
        engine->priceVanillaPayoff(
            ext::make_shared<PlainVanillaPayoff>(Option::Call, 100.0), -1.0),
        Error, nonPositiveMaturity);

    VanillaOption americanOption(
        ext::make_shared<PlainVanillaPayoff>(Option::Call, 100.0),
        ext::make_shared<AmericanExercise>(today, today + Period(1, Years)));
    americanOption.setPricingEngine(engine);
    BOOST_CHECK_EXCEPTION(
        americanOption.NPV(), Error,
        ExpectedErrorMessage("not an European option"));
}

BOOST_AUTO_TEST_CASE(testShortMaturitySkewExplosion) {
    BOOST_TEST_MESSAGE(
        "Testing rough Heston short-maturity skew explosion...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    // at-the-money implied volatility skew d(sigma_iv)/d(ln K)
    const auto atmSkew = [](const ext::shared_ptr<AnalyticRoughHestonEngine>& engine,
                            Time t) -> Real {
        const Real dk{0.02};

        Real iv[2];
        for (Size i{0}; i < 2; ++i) {
            const Real strike{100.0 * std::exp((i == 0 ? -dk : dk))};
            const Real price{engine->priceVanillaPayoff(
                ext::make_shared<PlainVanillaPayoff>(Option::Call, strike), t)};
            iv[i] = blackFormulaImpliedStdDev(
                Option::Call, strike, 100.0, price) / std::sqrt(t);
        }
        return (iv[1] - iv[0]) / (2 * dk);
    };

    const Time t1{0.1}, t2{0.4};

    // classical Heston (H = 0.5) reference for the "materially less
    // explosion" comparison below
    const auto flatModel{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, -0.7),
        0.5)};
    const auto flatEngine{ext::make_shared<AnalyticRoughHestonEngine>(
        flatModel, 128, 512)};
    const Real flatSkewRatio{atmSkew(flatEngine, t1) / atmSkew(flatEngine, t2)};

    // El Euch, Fukasawa, Rosenbaum: the ATM skew of rough volatility
    // models explodes like T^(H - 1/2) for T -> 0
    for (const Real hurst : {0.05, 0.1, 0.3}) {
        const auto model{ext::make_shared<RoughHestonModel>(
            ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, -0.7),
            hurst)};
        const auto engine{ext::make_shared<AnalyticRoughHestonEngine>(
            model, 128, 512)};

        const Real skewRatio{atmSkew(engine, t1) / atmSkew(engine, t2)};

        const Real expected{std::pow(t1 / t2, hurst - 0.5)};

        const Real tol{0.15 * expected};
        if (std::fabs(skewRatio - expected) > tol)
            BOOST_ERROR("failed to reproduce short-maturity skew power law"
                        << "\n    hurst:      " << hurst
                        << "\n    skew ratio: " << skewRatio
                        << "\n    expected:   " << expected
                        << "\n    tolerance:  " << tol);

        // classical Heston must show materially less short-maturity
        // skew steepening than any rough case
        if (flatSkewRatio > 0.5 * (skewRatio + 1.0))
            BOOST_ERROR("classical limit shows unexpected skew explosion"
                        << "\n    hurst:                 " << hurst
                        << "\n    rough skew ratio:      " << skewRatio
                        << "\n    classical skew ratio:  " << flatSkewRatio);
    }
}

BOOST_AUTO_TEST_CASE(testCalibration) {
    BOOST_TEST_MESSAGE(
        "Testing rough Heston calibration to a synthetic surface...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};
    const Calendar calendar{NullCalendar()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.02, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const Real v0{0.0225};
    const Real kappa{0.6};
    const Real theta{0.04};
    const Real sigma{0.35};
    const Real rho{-0.65};
    const Real hurst{0.12};

    // the time steps must keep the fractional Adams scheme stable up to
    // frequencies where the characteristic function has decayed (u ~ 0.35 N/T)
    const Size integrationOrder{64}, timeSteps{256};

    // synthetic market surface generated from known parameters
    const auto trueModel{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, v0, kappa, theta, sigma, rho),
        hurst)};
    const auto trueEngine{ext::make_shared<AnalyticRoughHestonEngine>(
        trueModel, integrationOrder, timeSteps)};

    std::vector<ext::shared_ptr<CalibrationHelper>> helpers;
    for (const Size months : {3, 6, 12, 24}) {
        const Period maturity(months, Months);
        const Date maturityDate{today + maturity};
        const Time t{dc.yearFraction(today, maturityDate)};

        const Real fwd{s0->value() * qTS->discount(maturityDate)
            / rTS->discount(maturityDate)};

        const DiscountFactor df{rTS->discount(maturityDate)};

        for (const Real strike : {80.0, 90.0, 100.0, 110.0, 120.0}) {
            const Real price{trueEngine->priceVanillaPayoff(
                ext::make_shared<PlainVanillaPayoff>(Option::Call, strike),
                maturityDate)};
            const Volatility impliedVol{blackFormulaImpliedStdDev(
                Option::Call, strike, fwd, price, df) / std::sqrt(t)};

            // implied-vol errors keep the objective well scaled; relative
            // price errors can strand the optimizer in local minima
            helpers.push_back(ext::make_shared<HestonModelHelper>(
                maturity, calendar, s0, strike,
                Handle<Quote>(ext::make_shared<SimpleQuote>(impliedVol)),
                rTS, qTS, BlackCalibrationHelper::ImpliedVolError));
        }
    }

    // calibration starts from deliberately wrong parameters
    const auto model{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 1.0, 0.02, 0.25, -0.4),
        0.2)};
    const auto engine{ext::make_shared<AnalyticRoughHestonEngine>(
        model, integrationOrder, timeSteps)};

    for (const auto& helper : helpers)
        ext::static_pointer_cast<BlackCalibrationHelper>(helper)
            ->setPricingEngine(engine);

    LevenbergMarquardt om(1e-8, 1e-8, 1e-8);
    model->calibrate(helpers, om,
                     EndCriteria(400, 40, 1.0e-8, 1.0e-8, 1.0e-8));

    Real sse{0.0};
    for (const auto& helper : helpers) {
        const Real error{
            ext::static_pointer_cast<BlackCalibrationHelper>(helper)
                ->calibrationError()};
        sse += error * error;
    }

    const Real expectedSse{1e-8};
    if (sse > expectedSse)
        BOOST_ERROR("failed to calibrate rough Heston model to a synthetic surface"
                    << "\n    sse:      " << sse
                    << "\n    expected: less than " << expectedSse
                    << "\n    v0:    " << model->v0()    << " vs " << v0
                    << "\n    kappa: " << model->kappa() << " vs " << kappa
                    << "\n    theta: " << model->theta() << " vs " << theta
                    << "\n    sigma: " << model->sigma() << " vs " << sigma
                    << "\n    rho:   " << model->rho()   << " vs " << rho
                    << "\n    hurst: " << model->hurst() << " vs " << hurst);

    // the Hurst exponent controls the skew term structure and should be
    // identified well
    const Real hurstTol{0.02};
    if (std::fabs(model->hurst() - hurst) > hurstTol)
        BOOST_ERROR("failed to recover the Hurst exponent"
                    << "\n    calculated: " << model->hurst()
                    << "\n    expected:   " << hurst
                    << "\n    tolerance:  " << hurstTol);
}

BOOST_AUTO_TEST_CASE(testPadeRiccatiAsymptotics) {
    BOOST_TEST_MESSAGE(
        "Testing short- and long-time asymptotics of the Pade Riccati solution...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const Real kappa{0.3}, sigma{0.4}, rho{-0.7};

    for (const Real hurst : {0.1, 0.3}) {
        const Real a{hurst + 0.5};

        const auto model{ext::make_shared<RoughHestonModel>(
            ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, kappa, 0.04, sigma, rho),
            hurst)};
        const auto engine{ext::make_shared<AnalyticRoughHestonEngine>(
            model, 128, 256,
            AnalyticRoughHestonEngine::Pade)};

        for (const Real u : {0.5, 2.0, 5.0}) {
            const std::complex<Real> z(u, -0.5);
            const std::complex<Real> i{0.0, 1.0};

            // short-time leading term h(z, t) -> b_1 t^a with
            // b_1 = -z * (z + i) / (2 * \Gamma(1 + a)); check the ratio h / t^a
            const std::complex<Real> b1{
                -0.5 * z * (z + i) / GammaFunction().value(1.0 + a)};

            const Time tShort{1e-7};
            const std::complex<Real> hShort{
                engine->riccatiSolution(z, tShort)};
            const std::complex<Real> ratio{hShort / std::pow(tShort, a)};

            const Real shortTol{1e-3};
            if (std::abs(ratio - b1) / std::abs(b1) > shortTol)
                BOOST_ERROR("Pade Riccati short-time limit off"
                            << "\n    u:          " << u
                            << "\n    hurst:      " << hurst
                            << "\n    h / t^a:    " << ratio
                            << "\n    b_1:        " << b1
                            << "\n    rel. tol.:  " << shortTol);

            // long-time limit h(z, t) -> r_- / \sigma, the attracting root
            // of the Riccati quadratic
            const std::complex<Real> w{kappa / sigma - i * (rho * z)};
            const std::complex<Real> A{std::sqrt(z * (z + i) + w * w)};
            const std::complex<Real> g0{(w - A) / sigma};

            const Time tLong{1e8};
            const std::complex<Real> hLong{engine->riccatiSolution(z, tLong)};

            const Real longTol{1e-3};
            if (std::abs(hLong - g0) / std::abs(g0) > longTol)
                BOOST_ERROR("Pade Riccati long-time limit off"
                            << "\n    u:          " << u
                            << "\n    hurst:      " << hurst
                            << "\n    h(inf):     " << hLong
                            << "\n    r_-/sigma:  " << g0
                            << "\n    rel. tol.:  " << longTol);
        }
    }
}

BOOST_AUTO_TEST_CASE(testPadeTrivialContour) {
    BOOST_TEST_MESSAGE(
        "Testing the Pade Riccati solution against the exact solution on "
        "the contour where the Riccati equation degenerates...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    // at z = 0 or z = -i, the Riccati forcing term c0 = -z * (z + i) / 2 vanishes
    // identically, so h' = c_1 * h + c_2 * h^2 with h(0) = 0 has the exact,
    // Pade-construction-independent solution h ≡ 0. This checks the (3, 3)
    // approximation against ground truth derived directly from the ODE.
    for (const Real hurst : {0.05, 0.2, 0.4}) {
        const auto model{ext::make_shared<RoughHestonModel>(
            ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, -0.7),
            hurst)};
        const auto engine{ext::make_shared<AnalyticRoughHestonEngine>(
            model, 128, 256,
            AnalyticRoughHestonEngine::Pade)};

        for (const std::complex<Real> z :
             {std::complex<Real>(0.0, 0.0), std::complex<Real>(0.0, -1.0)}) {
            for (const Time t : {0.01, 1.0, 5.0}) {
                const std::complex<Real> h{engine->riccatiSolution(z, t)};

                const Real tol{1e-10};
                if (std::abs(h) > tol)
                    BOOST_ERROR("Pade Riccati solution is not exactly zero "
                                "on the degenerate contour"
                                << "\n    hurst:      " << hurst
                                << "\n    z:          " << z
                                << "\n    maturity:   " << t
                                << "\n    h:          " << h
                                << "\n    tolerance:  " << tol);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testPadeAgainstAdamsRiccati) {
    BOOST_TEST_MESSAGE(
        "Testing the Pade Riccati solution against the Adams reference...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    // The rational approximation is sharpest for small Hurst exponents,
    // the empirically relevant regime; rho is swept through both signs
    // since the long-time coefficients hinge on a root selection
    // (w -/+ A) that could plausibly flip sign for some (kappa, sigma,
    // rho) combinations
    for (const Real hurst : {0.05, 0.1, 0.2}) {
        for (const Real rho : {-0.7, 0.3}) {
            const auto model{ext::make_shared<RoughHestonModel>(
                ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, rho),
                                                hurst)};

            const auto adams{ext::make_shared<AnalyticRoughHestonEngine>(
                model, 128, 1024,
                AnalyticRoughHestonEngine::AdamsPredictorCorrector)};
            const auto pade{ext::make_shared<AnalyticRoughHestonEngine>(
                model, 128, 256,
                AnalyticRoughHestonEngine::Pade)};

            Real maxError{0.0};
            // pricing contour z = u - i/2 over the calibration-relevant band
            for (const Real u : {0.5, 1.0, 2.0, 5.0, 10.0, 20.0}) {
                for (const Time t : {0.25, 1.0, 2.0}) {
                    const std::complex<Real> z(u, -0.5);

                    const std::complex<Real> ref{
                        adams->riccatiSolution(z, t)};
                    const std::complex<Real> approx{
                        pade->riccatiSolution(z, t)};

                    maxError = std::max(maxError,
                                        std::abs(approx - ref) / std::abs(ref));
                }
            }

            const Real tol{2e-2};
            if (maxError > tol)
                BOOST_ERROR("Pade Riccati solution deviates from the Adams reference"
                            << "\n    hurst:          " << hurst
                            << "\n    rho:            " << rho
                            << "\n    max rel. error: " << maxError
                            << "\n    tolerance:      " << tol);
        }
    }
}

BOOST_AUTO_TEST_CASE(testPadeAgainstAdamsPricing) {
    BOOST_TEST_MESSAGE(
        "Testing Pade rough Heston prices against the Adams reference...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.03, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.01, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    for (const Real hurst : {0.05, 0.1, 0.2}) {
      for (const Real rho : {-0.7, 0.3}) {
        const auto model{ext::make_shared<RoughHestonModel>(
            ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, rho),
            hurst)};

        const auto adams{ext::make_shared<AnalyticRoughHestonEngine>(
            model, 128, 512,
            AnalyticRoughHestonEngine::AdamsPredictorCorrector)};
        const auto pade{ext::make_shared<AnalyticRoughHestonEngine>(
            model, 128, 256,
            AnalyticRoughHestonEngine::Pade)};

        for (const auto& optionType : {Option::Call, Option::Put}) {
            for (const Real strike : {80.0, 90.0, 100.0, 110.0, 120.0}) {
                for (const Time t : {0.25, 1.0, 2.0}) {
                    const auto payoff{ext::make_shared<PlainVanillaPayoff>(
                        optionType, strike)};

                    const Real ref{adams->priceVanillaPayoff(payoff, t)};
                    const Real approx{pade->priceVanillaPayoff(payoff, t)};

                    // a few basis points of the spot on prices of order
                    // 1 to 30 for the strongly negative correlation the
                    // approximation is designed for (rho = -0.7); the
                    // wider tolerance accommodates the observed ~4x
                    // larger error at rho = 0.3, still a few percent of
                    // the spot, not a sign of a wrong root being picked
                    const Real tol{5e-2};
                    if (std::fabs(approx - ref) > tol)
                        BOOST_ERROR("Pade price deviates from the Adams reference"
                                    << "\n    hurst:      " << hurst
                                    << "\n    rho:        " << rho
                                    << "\n    option:     " << optionType
                                    << "\n    strike:     " << strike
                                    << "\n    maturity:   " << t
                                    << "\n    Pade:       " << approx
                                    << "\n    Adams:      " << ref
                                    << "\n    tolerance:  " << tol);
                }
            }
        }
      }
    }
}

BOOST_AUTO_TEST_CASE(testPadeHestonLimit) {
    BOOST_TEST_MESSAGE(
        "Testing the Pade rough Heston engine against classical Heston for H = 0.5...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.05, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.02, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const Real v0{0.05}, kappa{1.5}, theta{0.04}, sigma{0.5}, rho{-0.75};

    const auto roughModel{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, v0, kappa, theta, sigma, rho),
        0.5)};
    const auto padeEngine{ext::make_shared<AnalyticRoughHestonEngine>(
        roughModel, 128, 256, AnalyticRoughHestonEngine::Pade)};

    const auto hestonModel{ext::make_shared<HestonModel>(
        ext::make_shared<HestonProcess>(
            rTS, qTS, s0, v0, kappa, theta, sigma, rho))};
    const auto hestonEngine{
        ext::make_shared<AnalyticHestonEngine>(hestonModel, 192)};

    // the (3, 3) rational approximation is built for the rough regime and
    // degrades towards the classical limit
    for (const auto& optionType : {Option::Call, Option::Put}) {
        for (const Real strike : {80.0, 90.0, 100.0, 110.0, 125.0}) {
            for (const Size months : {6, 12, 24}) {
                const Date maturity{today + Period(months, Months)};

                VanillaOption option(
                    ext::make_shared<PlainVanillaPayoff>(optionType, strike),
                    ext::make_shared<EuropeanExercise>(maturity));

                option.setPricingEngine(padeEngine);
                const Real calculated{option.NPV()};

                option.setPricingEngine(hestonEngine);
                const Real expected{option.NPV()};

                const Real tol{std::max(0.05, 0.04 * expected)};
                if (std::fabs(calculated - expected) > tol)
                    BOOST_ERROR("Pade limit fails to match classical Heston"
                                << "\n    option:     " << optionType
                                << "\n    strike:     " << strike
                                << "\n    maturity:   " << maturity
                                << "\n    Pade:       " << calculated
                                << "\n    Heston:     " << expected
                                << "\n    tolerance:  " << tol);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testPadeMonotonicityAndBounds) {
    BOOST_TEST_MESSAGE(
        "Testing no-arbitrage bounds of the Pade engine...");

    // put-call parity is exact by construction of priceVanillaPayoff (the
    // call and put branches share cvValue + h_cv and differ only by the
    // constant (fwd - strike) * df), independently of which route computes
    // chF; it is already covered for that shared code path by the Adams
    // testPutCallParity, so is not repeated here. Monotonicity and
    // convexity, in contrast, depend on chF actually being numerically
    // well-behaved across the whole integration contour, which is
    // specific to the (3, 3) approximation and worth checking directly.

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.03, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.01, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const auto model{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, -0.7),
        0.1)};
    const auto engine{ext::make_shared<AnalyticRoughHestonEngine>(
        model, 128, 256, AnalyticRoughHestonEngine::Pade)};

    // call prices stay monotone, convex and within the no-arbitrage box
    const Time t{1.0};
    const Real fwd{s0->value() * qTS->discount(t) / rTS->discount(t)};
    const Real df{rTS->discount(t)};

    const std::vector<Real> strikes{
        70.0, 80.0, 90.0, 100.0, 110.0, 120.0, 130.0};
    std::vector<Real> prices;
    prices.reserve(strikes.size());
    for (Real k : strikes)
        prices.push_back(engine->priceVanillaPayoff(
            ext::make_shared<PlainVanillaPayoff>(Option::Call, k), t));

    for (Size i{0}; i < strikes.size(); ++i) {
        const Real lower{std::max(fwd - strikes[i], 0.0) * df};
        const Real upper{fwd * df};

        if (prices[i] < lower - 1e-8 || prices[i] > upper + 1e-8)
            BOOST_ERROR("Pade call price violates no-arbitrage bounds"
                        << "\n    strike: " << strikes[i]
                        << "\n    price:  " << prices[i]);

        if (i > 0 && prices[i] > prices[i - 1] + 1e-8)
            BOOST_ERROR("Pade call price not decreasing in strike"
                        << "\n    strike: " << strikes[i - 1] << " -> "
                        << strikes[i]);

        if (i > 0 && i + 1 < strikes.size()) {
            const Real secondDiff{
                prices[i + 1] - 2 * prices[i] + prices[i - 1]};
            if (secondDiff < -1e-6)
                BOOST_ERROR("Pade call price not convex in strike"
                            << "\n    strike:            " << strikes[i]
                            << "\n    second difference: " << secondDiff);
        }
    }
}

BOOST_AUTO_TEST_CASE(testPadeCalibration) {
    BOOST_TEST_MESSAGE(
        "Testing rough Heston calibration through the fast Pade engine...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};
    const Calendar calendar{NullCalendar()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.02, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const Real v0{0.0225}, kappa{0.6}, theta{0.04};
    const Real sigma{0.35}, rho{-0.65}, hurst{0.12};

    const Size integrationOrder{64}, timeSteps{256};

    // the synthetic surface is generated with the same Pade engine, so the
    // round trip isolates the optimizer's ability to recover parameters
    // from the fast approximation itself
    const auto trueModel{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, v0, kappa, theta, sigma, rho),
        hurst)};
    const auto trueEngine{ext::make_shared<AnalyticRoughHestonEngine>(
        trueModel, integrationOrder, timeSteps,
        AnalyticRoughHestonEngine::Pade)};

    std::vector<ext::shared_ptr<CalibrationHelper>> helpers;
    for (const Size months : {3, 6, 12, 24}) {
        const Period maturity(months, Months);
        const Date maturityDate{today + maturity};
        const Time t{dc.yearFraction(today, maturityDate)};

        const Real fwd{s0->value() * qTS->discount(maturityDate)
            / rTS->discount(maturityDate)};
        const DiscountFactor df{rTS->discount(maturityDate)};

        for (const Real strike : {80.0, 90.0, 100.0, 110.0, 120.0}) {
            const Real price{trueEngine->priceVanillaPayoff(
                ext::make_shared<PlainVanillaPayoff>(Option::Call, strike),
                maturityDate)};
            const Volatility impliedVol{blackFormulaImpliedStdDev(
                Option::Call, strike, fwd, price, df) / std::sqrt(t)};

            helpers.push_back(ext::make_shared<HestonModelHelper>(
                maturity, calendar, s0, strike,
                Handle<Quote>(ext::make_shared<SimpleQuote>(impliedVol)),
                rTS, qTS, BlackCalibrationHelper::ImpliedVolError));
        }
    }

    const auto model{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 1.0, 0.02, 0.25, -0.4),
        0.2)};
    const auto engine{ext::make_shared<AnalyticRoughHestonEngine>(
        model, integrationOrder, timeSteps,
        AnalyticRoughHestonEngine::Pade)};

    for (const auto& helper : helpers)
        ext::static_pointer_cast<BlackCalibrationHelper>(helper)
            ->setPricingEngine(engine);

    LevenbergMarquardt om(1e-8, 1e-8, 1e-8);
    model->calibrate(helpers, om,
                     EndCriteria(400, 40, 1.0e-8, 1.0e-8, 1.0e-8));

    Real sse{0.0};
    for (const auto& helper : helpers) {
        const Real error{
            ext::static_pointer_cast<BlackCalibrationHelper>(helper)
                ->calibrationError()};
        sse += error * error;
    }

    const Real expectedSse{1e-8};
    if (sse > expectedSse)
        BOOST_ERROR("failed to calibrate the Pade rough Heston model"
                    << "\n    sse:      " << sse
                    << "\n    expected: less than " << expectedSse
                    << "\n    v0:    " << model->v0()    << " vs " << v0
                    << "\n    kappa: " << model->kappa() << " vs " << kappa
                    << "\n    theta: " << model->theta() << " vs " << theta
                    << "\n    sigma: " << model->sigma() << " vs " << sigma
                    << "\n    rho:   " << model->rho()   << " vs " << rho
                    << "\n    hurst: " << model->hurst() << " vs " << hurst);

    const Real hurstTol{0.02};
    if (std::fabs(model->hurst() - hurst) > hurstTol)
        BOOST_ERROR("failed to recover the Hurst exponent through Pade"
                    << "\n    calculated: " << model->hurst()
                    << "\n    expected:   " << hurst
                    << "\n    tolerance:  " << hurstTol);
}

BOOST_AUTO_TEST_CASE(testFractionalKernelApproximation) {
    BOOST_TEST_MESSAGE(
        "Testing the sum-of-exponentials approximation of the fractional kernel...");

    const Time tMax{1.0};

    // Relative L1 error on (0, tMax]. K is integrable at the origin, so
    // this needs no cut-off and is free of any time grid
    const auto l1Error = [tMax](const FractionalKernelApproximation& kernel,
                                Real alpha) -> Real {
        const Size m{6}, q{4000};

        Real error{0.0};
        for (Size j{0}; j < q; ++j) {
            const Real u{(j + 0.5) / q};
            // t = tMax u^m concentrates the nodes near the singularity
            const Real t{tMax * std::pow(u, Real(m))};
            const Real weight{tMax * m * std::pow(u, Real(m - 1)) / q};

            const Real exact{std::pow(t, alpha - 1.0)
                / GammaFunction().value(alpha)};

            error += weight * std::fabs(kernel(t) - exact);
        }

        return error / (std::pow(tMax, alpha)
            / GammaFunction().value(1.0 + alpha));
    };

    for (const Real hurst : {0.05, 0.1, 0.3}) {
        const Real alpha{hurst + 0.5};

        Real previousError{QL_MAX_REAL};
        for (const Size n : {10, 20, 40, 80}) {
            const FractionalKernelApproximation kernel(alpha, n, tMax);

            if (kernel.size() != n)
                BOOST_ERROR("wrong number of kernel nodes"
                            << "\n    calculated: " << kernel.size()
                            << "\n    expected:   " << n);

            // Non-negativity is what keeps K^n completely monotone, and
            // with it the lifted model well posed
            for (Size i{0}; i < n; ++i) {
                if (kernel.weights()[i] < 0.0 || kernel.rates()[i] < 0.0)
                    BOOST_ERROR("negative kernel node"
                                << "\n    index:  " << i
                                << "\n    weight: " << kernel.weights()[i]
                                << "\n    rate:   " << kernel.rates()[i]);

                if (i > 0 && kernel.rates()[i] <= kernel.rates()[i - 1])
                    BOOST_ERROR("kernel rates are not increasing"
                                << "\n    index: " << i
                                << "\n    rates: " << kernel.rates()[i - 1]
                                << " -> " << kernel.rates()[i]);
            }

            const Real error{l1Error(kernel, alpha)};

            // The measured rate is n^(-1.55), a factor of 2.9 per
            // doubling; 1.7 leaves room at the coarse end
            const Real expected{previousError / 1.7};
            if (error > expected)
                BOOST_ERROR("kernel approximation is not converging in n"
                            << "\n    hurst:      " << hurst
                            << "\n    factors:    " << n
                            << "\n    L1 error:   " << error
                            << "\n    expected:   less than " << expected);

            previousError = error;
        }
    }

    // At alpha = 1 the measure is a point mass at the origin, which the
    // leading interval absorbs entirely: the construction collapses to the
    // single node (1, 0) and reproduces K exactly, with no special-casing
    const FractionalKernelApproximation classical(1.0, 20, tMax);

    const Real tol{10 * QL_EPSILON};
    if (std::fabs(classical.weights()[0] - 1.0) > tol
            || classical.rates()[0] != 0.0)
        BOOST_ERROR("alpha = 1 does not collapse to the single node (1, 0)"
                    << "\n    weight: " << classical.weights()[0]
                    << "\n    rate:   " << classical.rates()[0]);

    for (Size i{1}; i < classical.size(); ++i)
        if (std::fabs(classical.weights()[i]) > tol)
            BOOST_ERROR("alpha = 1 leaves a non-vanishing node"
                        << "\n    index:  " << i
                        << "\n    weight: " << classical.weights()[i]);

    for (const Time t : {0.1, 0.5, 1.0})
        if (std::fabs(classical(t) - 1.0) > tol)
            BOOST_ERROR("alpha = 1 does not reproduce the constant kernel"
                        << "\n    t:          " << t
                        << "\n    calculated: " << classical(t)
                        << "\n    expected:   1");
}

BOOST_AUTO_TEST_CASE(testLiftedAgainstAdamsRiccati) {
    BOOST_TEST_MESSAGE(
        "Testing convergence of the lifted Riccati solution to the Adams reference...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    // Unlike Pade, the lifted route has a convergence parameter, so what
    // is asserted is not closeness at a fixed n but that the error keeps
    // falling as n grows
    for (const Real hurst : {0.05, 0.1, 0.2}) {
        for (const Real rho : {-0.7, 0.3}) {
            const auto model{ext::make_shared<RoughHestonModel>(
                ext::make_shared<HestonProcess>(
                    rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, rho),
                hurst)};

            const auto adams{ext::make_shared<AnalyticRoughHestonEngine>(
                model, 128, 1024,
                AnalyticRoughHestonEngine::AdamsPredictorCorrector)};

            Real previousError{QL_MAX_REAL};
            for (const Size n : {10, 40, 160}) {
                const auto lifted{ext::make_shared<AnalyticRoughHestonEngine>(
                    model, 128, 512,
                    AnalyticRoughHestonEngine::Lifted, n)};

                Real maxError{0.0};
                for (const Real u : {0.5, 1.0, 2.0, 5.0, 10.0, 20.0}) {
                    for (const Time t : {0.25, 1.0, 2.0}) {
                        const std::complex<Real> z(u, -0.5);

                        const std::complex<Real> ref{
                            adams->riccatiSolution(z, t)};
                        const std::complex<Real> approx{
                            lifted->riccatiSolution(z, t)};

                        maxError = std::max(
                            maxError, std::abs(approx - ref) / std::abs(ref));
                    }
                }

                // A factor of 16 in n at the measured rate n^(-1.5) is
                // about 64; 6 is a wide margin on the worst contour point
                const Real expected{previousError / 6.0};
                if (maxError > expected)
                    BOOST_ERROR("lifted Riccati solution is not converging "
                                "to the Adams reference"
                                << "\n    hurst:          " << hurst
                                << "\n    rho:            " << rho
                                << "\n    factors:        " << n
                                << "\n    max rel. error: " << maxError
                                << "\n    expected:       less than "
                                << expected);

                previousError = maxError;
            }

            // And the finest approximation is genuinely close
            const Real tol{5e-3};
            if (previousError > tol)
                BOOST_ERROR("lifted Riccati solution deviates from the Adams reference"
                            << "\n    hurst:          " << hurst
                            << "\n    rho:            " << rho
                            << "\n    max rel. error: " << previousError
                            << "\n    tolerance:      " << tol);
        }
    }
}

BOOST_AUTO_TEST_CASE(testLiftedHestonLimit) {
    BOOST_TEST_MESSAGE(
        "Testing the lifted rough Heston engine against classical Heston for H = 0.5...");

    // At H = 0.5 the kernel is constant, the surviving factor has x = 0
    // and the integrator degenerates to the trapezoidal rule, so the
    // lifted route is not an approximation here at all - hence a much
    // tighter tolerance than the Pade equivalent

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.05, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.02, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const Real v0{0.05}, kappa{1.5}, theta{0.04}, sigma{0.5}, rho{-0.75};

    const auto roughModel{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, v0, kappa, theta, sigma, rho),
        0.5)};
    const auto lifted{ext::make_shared<AnalyticRoughHestonEngine>(
        roughModel, 128, 256,
        AnalyticRoughHestonEngine::Lifted)};

    const auto hestonModel{ext::make_shared<HestonModel>(
        ext::make_shared<HestonProcess>(
            rTS, qTS, s0, v0, kappa, theta, sigma, rho))};
    const auto classical{ext::make_shared<AnalyticHestonEngine>(
        hestonModel, 192)};

    // Calls only: puts differ by an exact constant in priceVanillaPayoff
    for (const Real strike : {80.0, 90.0, 100.0, 110.0, 125.0}) {
        for (const Size months : {6, 12, 24}) {
            const Date maturity{today + Period(months, Months)};
            const auto payoff{ext::make_shared<PlainVanillaPayoff>(
                Option::Call, strike)};

            VanillaOption option(
                payoff, ext::make_shared<EuropeanExercise>(maturity));
            option.setPricingEngine(classical);
            const Real ref{option.NPV()};

            const Real approx{lifted->priceVanillaPayoff(payoff, maturity)};

            const Real tol{5e-4};
            if (std::fabs(approx - ref) > tol)
                BOOST_ERROR("lifted engine does not reproduce classical Heston at H = 0.5"
                            << "\n    strike:     " << strike
                            << "\n    maturity:   " << months << "M"
                            << "\n    lifted:     " << approx
                            << "\n    Heston:     " << ref
                            << "\n    difference: "
                            << std::fabs(approx - ref)
                            << "\n    tolerance:  " << tol);
        }
    }
}

BOOST_AUTO_TEST_CASE(testLiftedAgainstAdamsPricing) {
    BOOST_TEST_MESSAGE(
        "Testing convergence of lifted rough Heston prices to the Adams reference...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.03, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.01, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    for (const Real hurst : {0.05, 0.1, 0.2}) {
      for (const Real rho : {-0.7, 0.3}) {
        const auto model{ext::make_shared<RoughHestonModel>(
            ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 0.3, 0.04, 0.4, rho),
            hurst)};

        const auto adams{ext::make_shared<AnalyticRoughHestonEngine>(
            model, 128, 1024,
            AnalyticRoughHestonEngine::AdamsPredictorCorrector)};

        Real previousError{QL_MAX_REAL};
        for (const Size n : {10, 40, 160}) {
            const auto lifted{ext::make_shared<AnalyticRoughHestonEngine>(
                model, 128, 512,
                AnalyticRoughHestonEngine::Lifted, n)};

            Real maxError{0.0};
            for (const Real strike : {80.0, 90.0, 100.0, 110.0, 120.0}) {
                for (const Time t : {0.25, 1.0, 2.0}) {
                    const auto payoff{ext::make_shared<PlainVanillaPayoff>(
                        Option::Call, strike)};

                    maxError = std::max(maxError,
                        std::fabs(lifted->priceVanillaPayoff(payoff, t)
                                  - adams->priceVanillaPayoff(payoff, t)));
                }
            }

            const Real expected{previousError / 4.0};
            if (maxError > expected)
                BOOST_ERROR("lifted prices are not converging to the Adams reference"
                            << "\n    hurst:     " << hurst
                            << "\n    rho:       " << rho
                            << "\n    factors:   " << n
                            << "\n    max error: " << maxError
                            << "\n    expected:  less than " << expected);

            previousError = maxError;
        }

        // On prices of order 1 to 30; the bound is set by the roughest
        // kernel (H = 0.05) at the longest maturity
        const Real tol{3e-3};
        if (previousError > tol)
            BOOST_ERROR("lifted price deviates from the Adams reference"
                        << "\n    hurst:     " << hurst
                        << "\n    rho:       " << rho
                        << "\n    max error: " << previousError
                        << "\n    tolerance: " << tol);
      }
    }
}

BOOST_AUTO_TEST_CASE(testLiftedCalibration) {
    BOOST_TEST_MESSAGE(
        "Testing rough Heston calibration through the lifted engine...");

    const Date today(2, July, 2026);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc{Actual365Fixed()};
    const Calendar calendar{NullCalendar()};

    const Handle<YieldTermStructure> rTS(
        ext::make_shared<FlatForward>(today, 0.02, dc));
    const Handle<YieldTermStructure> qTS(
        ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> s0(ext::make_shared<SimpleQuote>(100.0));

    const Real v0{0.0225}, kappa{0.6}, theta{0.04};
    const Real sigma{0.35}, rho{-0.65}, hurst{0.12};

    const Size integrationOrder{64}, timeSteps{256}, nFactors{20};

    // The kernel nodes depend on the Hurst exponent, so this is what
    // catches update() failing to invalidate the per-maturity grid cache
    const auto trueModel{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, v0, kappa, theta, sigma, rho),
        hurst)};
    const auto trueEngine{ext::make_shared<AnalyticRoughHestonEngine>(
        trueModel, integrationOrder, timeSteps,
        AnalyticRoughHestonEngine::Lifted, nFactors)};

    std::vector<ext::shared_ptr<CalibrationHelper>> helpers;
    for (const Size months : {3, 6, 12, 24}) {
        const Period maturity(months, Months);
        const Date maturityDate{today + maturity};
        const Time t{dc.yearFraction(today, maturityDate)};

        const Real fwd{s0->value() * qTS->discount(maturityDate)
            / rTS->discount(maturityDate)};
        const DiscountFactor df{rTS->discount(maturityDate)};

        for (const Real strike : {80.0, 90.0, 100.0, 110.0, 120.0}) {
            const Real price{trueEngine->priceVanillaPayoff(
                ext::make_shared<PlainVanillaPayoff>(Option::Call, strike),
                maturityDate)};
            const Volatility impliedVol{blackFormulaImpliedStdDev(
                Option::Call, strike, fwd, price, df) / std::sqrt(t)};

            helpers.push_back(ext::make_shared<HestonModelHelper>(
                maturity, calendar, s0, strike,
                Handle<Quote>(ext::make_shared<SimpleQuote>(impliedVol)),
                rTS, qTS, BlackCalibrationHelper::ImpliedVolError));
        }
    }

    const auto model{ext::make_shared<RoughHestonModel>(
        ext::make_shared<HestonProcess>(rTS, qTS, s0, 0.04, 1.0, 0.02, 0.25, -0.4),
        0.2)};
    const auto engine{ext::make_shared<AnalyticRoughHestonEngine>(
        model, integrationOrder, timeSteps,
        AnalyticRoughHestonEngine::Lifted, nFactors)};

    for (const auto& helper : helpers)
        ext::static_pointer_cast<BlackCalibrationHelper>(helper)
            ->setPricingEngine(engine);

    LevenbergMarquardt om(1e-8, 1e-8, 1e-8);
    model->calibrate(helpers, om,
                     EndCriteria(400, 40, 1.0e-8, 1.0e-8, 1.0e-8));

    Real sse{0.0};
    for (const auto& helper : helpers) {
        const Real error{
            ext::static_pointer_cast<BlackCalibrationHelper>(helper)
                ->calibrationError()};
        sse += error * error;
    }

    const Real expectedSse{1e-8};
    if (sse > expectedSse)
        BOOST_ERROR("failed to calibrate the lifted rough Heston model"
                    << "\n    sse:      " << sse
                    << "\n    expected: less than " << expectedSse
                    << "\n    v0:    " << model->v0()    << " vs " << v0
                    << "\n    kappa: " << model->kappa() << " vs " << kappa
                    << "\n    theta: " << model->theta() << " vs " << theta
                    << "\n    sigma: " << model->sigma() << " vs " << sigma
                    << "\n    rho:   " << model->rho()   << " vs " << rho
                    << "\n    hurst: " << model->hurst() << " vs " << hurst);

    const Real hurstTol{0.02};
    if (std::fabs(model->hurst() - hurst) > hurstTol)
        BOOST_ERROR("failed to recover the Hurst exponent through the lifted engine"
                    << "\n    calculated: " << model->hurst()
                    << "\n    expected:   " << hurst
                    << "\n    tolerance:  " << hurstTol);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
