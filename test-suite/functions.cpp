/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2003 Ferdinando Ametrano
 Copyright (C) 2014 Klaus Spanderen
 Copyright (C) 2015 Johannes Göttker-Schnetmann
 Copyright (C) 2026 Ishaan Chandra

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
#include <ql/math/comparison.hpp>
#include <ql/math/factorial.hpp>
#include <ql/math/distributions/gammadistribution.hpp>
#include <ql/math/modifiedbessel.hpp>
#include <ql/math/expm1.hpp>
#include <ql/math/errorfunction.hpp>
#include <ql/mathconstants.hpp>
#include <iomanip>
#include <vector>

using namespace QuantLib;
using namespace boost::unit_test_framework;

using std::exp;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(FunctionsTests)

BOOST_AUTO_TEST_CASE(testFactorial) {

    BOOST_TEST_MESSAGE("Testing factorial numbers...");

    Real expected = 1.0;
    Real calculated = Factorial::get(0);
    if (calculated!=expected)
        BOOST_FAIL("Factorial(0) = " << calculated);

    for (Natural i=1; i<171; ++i) {
        expected *= i;
        calculated = Factorial::get(i);
        if (std::fabs(calculated-expected)/expected > 1.0e-9)
            BOOST_FAIL("Factorial(" << i << ")" <<
                       std::setprecision(16) << std::scientific <<
                       "\n calculated: " << calculated <<
                       "\n   expected: " << expected <<
                       "\n rel. error: " <<
                       std::fabs(calculated-expected)/expected);
    }
}

BOOST_AUTO_TEST_CASE(testGammaFunction) {

    BOOST_TEST_MESSAGE("Testing Gamma function...");

    Real expected = 0.0;
    Real calculated = GammaFunction().logValue(1);
    if (std::fabs(calculated) > 1.0e-15)
        BOOST_ERROR("GammaFunction(1)\n"
                    << std::setprecision(16) << std::scientific
                    << "    calculated: " << calculated << "\n"
                    << "    expected:   " << expected);

    for (Size i=2; i<9000; i++) {
        expected  += std::log(Real(i));
        calculated = GammaFunction().logValue(static_cast<Real>(i+1));
        if (std::fabs(calculated-expected)/expected > 1.0e-9)
            BOOST_ERROR("GammaFunction(" << i << ")\n"
                        << std::setprecision(16) << std::scientific
                        << "    calculated: " << calculated << "\n"
                        << "    expected:   " << expected << "\n"
                        << "    rel. error: "
                        << std::fabs(calculated-expected)/expected);
    }
}

BOOST_AUTO_TEST_CASE(testGammaValues) {

    BOOST_TEST_MESSAGE("Testing Gamma values...");

    // reference results are calculated with R
    Real tasks[][3] = {
            { 0.0001, 9999.422883231624, 1e3},
            { 1.2, 0.9181687423997607, 1e3},
            { 7.3, 1271.4236336639089586, 1e3},
            {-1.1, 9.7148063829028946, 1e3},
            {-4.001,-41.6040228304425312, 1e3},
            {-4.999, -8.347576090315059, 1e3},
            {-19.000001, 8.220610833201313e-12, 1e8},
            {-19.5, 5.811045977502255e-18, 1e3},
            {-21.000001, 1.957288098276488e-14, 1e8},
            {-21.5, 1.318444918321553e-20, 1e6}
    };

    for (auto& task : tasks) {
        const Real x = task[0];
        const Real expected = task[1];
        const Real calculated = GammaFunction().value(x);
        const Real tol = task[2] * QL_EPSILON * std::fabs(expected);

        if (std::fabs(calculated - expected) > tol) {
            BOOST_ERROR("GammaFunction(" << x << ")\n"
                        << std::setprecision(16) << std::scientific
                        << "    calculated: " << calculated << "\n"
                        << "    expected:   " << expected << "\n"
                        << "    rel. error: "
                        << std::fabs(calculated-expected)/expected);
        }
    }
}

BOOST_AUTO_TEST_CASE(testCumulativeGammaDistribution) {
    BOOST_TEST_MESSAGE("Testing cumulative gamma distribution...");

    CumulativeGammaDistribution exponential(1.0);
    BOOST_CHECK_EQUAL(exponential(-1.0), 0.0);
    BOOST_CHECK_EQUAL(exponential(0.0), 0.0);
    QL_CHECK_CLOSE(exponential(0.5), 1.0 - std::exp(-0.5), 1.0e-5);
    QL_CHECK_CLOSE(exponential(2.0), 1.0 - std::exp(-2.0), 1.0e-5);

    CumulativeGammaDistribution shapeTwo(2.0);
    QL_CHECK_CLOSE(shapeTwo(1.0), 1.0 - 2.0 * std::exp(-1.0), 1.0e-5);
    QL_CHECK_CLOSE(shapeTwo(4.0), 1.0 - 5.0 * std::exp(-4.0), 1.0e-5);

    BOOST_CHECK_EXCEPTION(
        CumulativeGammaDistribution(0.0), Error,
        ExpectedErrorMessage("invalid parameter for gamma distribution"));
    BOOST_CHECK_EXCEPTION(
        CumulativeGammaDistribution(-1.0), Error,
        ExpectedErrorMessage("invalid parameter for gamma distribution"));
    BOOST_CHECK_EXCEPTION(
        GammaFunction().logValue(0.0), Error,
        ExpectedErrorMessage("positive argument required"));
}

BOOST_AUTO_TEST_CASE(testCumulativeGammaDistributionLargeShapes) {
    BOOST_TEST_MESSAGE("Testing cumulative gamma distribution for large shapes...");

    // shape a, x and the regularized incomplete gamma function P(a, x), calculated with
    // mpmath 1.3.0 at 60 digits
    const Real data[][3] = {// moderate shapes
                            {2.0, 2.0, 0.59399415029016192},
                            {10.0, 9.0, 0.41259175566805859},
                            {100.0, 100.0, 0.51329879827914866},
                            {200.0, 200.0, 0.50940341800723633},
                            // large shapes, around and on both sides of x = a
                            {500.0, 480.0, 0.1862819731903246},
                            {500.0, 500.0, 0.50594714617076036},
                            {500.0, 505.0, 0.59396684905226404},
                            {500.0, 520.0, 0.8153088509012564},
                            {1000.0, 1000.0, 0.50420524418021551},
                            {10000.0, 10000.0, 0.5013298083399552},
                            {1000000.0, 1000000.0, 0.50013298076087259},
                            {1000000.0, 1002000.0, 0.97719590410123014},
                            // lower tails
                            {50.0, 25.0, 6.953305247616099e-6},
                            {200.0, 100.0, 9.3431500729883903e-19},
                            {1000.0, 500.0, 3.2982727970670996e-86},
                            // upper tails, where the previous implementation was accurate as well
                            {100.0, 150.0, 0.99999407545966452},
                            {200.0, 300.0, 0.99999999966288967},
                            {2000.0, 2200.0, 0.99999283007491176},
                            {10000.0, 10500.0, 0.99999957241275449}};

    for (const auto& row : data) {
        BOOST_TEST_CONTEXT("shape " << row[0] << ", x " << row[1]) {
            CumulativeGammaDistribution cumulative(row[0]);
            Real calculated = Null<Real>();
            BOOST_CHECK_NO_THROW(calculated = cumulative(row[1]));
            if (calculated != Null<Real>())
                QL_CHECK_CLOSE_FRACTION(calculated, row[2], 1.0e-12);
        }
    }
}

BOOST_AUTO_TEST_CASE(testModifiedBesselFunctions) {
    BOOST_TEST_MESSAGE("Testing modified Bessel function of first and second kind...");

    /* reference values are computed with R and the additional package Bessel
     * http://cran.r-project.org/web/packages/Bessel
     */

    Real r[][4] = {
        {-1.3, 2.0, 1.2079888436539505, 0.1608243636110430},
        { 1.3, 2.0, 1.2908192151358788, 0.1608243636110430},
        { 0.001, 2.0, 2.2794705965773794, 0.1138938963603362},
        { 1.2, 0.5,   0.1768918783499572, 2.1086579232338192},
        { 2.3, 0.1, 0.00037954958988425198, 572.096866928290183},
        {-2.3, 1.1, 1.07222017902746969, 1.88152553684107371},
        {-10.0001, 1.1, 13857.7715614282552, 69288858.9474423379}
    };

    for (auto& i : r) {
        const Real nu = i[0];
        const Real x = i[1];
        const Real expected_i = i[2];
        const Real expected_k = i[3];
        const Real tol_i = 5e4 * QL_EPSILON*std::fabs(expected_i);
        const Real tol_k = 5e4 * QL_EPSILON
                           * std::max(std::fabs(expected_k), std::fabs(expected_i));

        const Real calculated_i = modifiedBesselFunction_i(nu, x);
        const Real calculated_k = modifiedBesselFunction_k(nu, x);

        if (std::fabs(expected_i - calculated_i) > tol_i) {
            BOOST_ERROR("failed to reproduce modified Bessel "
                       << "function of first kind"
                       << std::setprecision(16) << std::scientific
                       << "\n order     : " << nu
                       << "\n argument  : " << x
                       << "\n calculated: " << calculated_i
                       << "\n expected  : " << expected_i
                       << "\n difference: " << std::fabs(expected_i - calculated_i)
                       << "\n tolerance : " << tol_i);
        }
        if (std::fabs(expected_k - calculated_k) > tol_k) {
            BOOST_ERROR("failed to reproduce modified Bessel "
                       << "function of second kind"
                       << std::setprecision(16) << std::scientific
                       << "\n order     : " << nu
                       << "\n argument  : " << x
                       << "\n calculated: " << calculated_k
                       << "\n expected  : " << expected_k
                       << "\n difference: " << std::fabs(expected_k - calculated_k)
                       << "\n tolerance : " << tol_k);
        }
    }

    Real c[][7] = {
        {-1.3, 2.0, 0.0, 1.2079888436539505, 0.0,
                         0.1608243636110430, 0.0},
        { 1.2, 1.5, 0.3, 0.7891550871263575, 0.2721408731632123,
                         0.275126507673411, -0.1316314405663727},
        { 1.2, -1.5,0.0,-0.6650597524355781, -0.4831941938091643,
                        -0.251112360556051, -2.400130904230102},
        {-11.2, 1.5, 0.3,12780719.20252659, 16401053.26770633,
                        -34155172.65672453, -43830147.36759921},
        { 1.2, -1.5,2.0,-0.3869803778520574, 0.9756701796853728,
                        -3.111629716783005, 0.6307859871879062},
        { 1.2, 0.0, 9.9999,-0.03507838078252647, 0.1079601550451466,
                        -0.05979939995451453, 0.3929814473878203},
        { 1.2, 0.0, 10.1, -0.02782046891519293, 0.08562259917678558,
                        -0.02035685034691133, 0.3949834389686676},
        { 1.2, 0.0, 12.1, 0.07092110620741207, -0.2182727210128104,
                        0.3368505862966958, -0.1299038064313366},
        { 1.2, 0.0, 14.1,-0.03014378676768797, 0.09277303628303372,
                        -0.237531022649052, -0.2351923034581644},
        { 1.2, 0.0, 16.1,-0.03823210284792657, 0.1176663135266562,
                        -0.1091239402448228, 0.2930535651966139},
        { 1.2, 0.0, 18.1,0.05626742394733754, -0.173173324361983,
                        0.2941636588154642, -0.02023355577954348},
        { 1.2, 0.0, 180.1,-0.001230682086826484, 0.003787649998122361,
                        0.02284509628723454, 0.09055419580980778},
        { 1.2, 0.0, 21.0,-0.04746415965014021, 0.1460796627610969,
                        -0.2693825171336859, -0.04830804448126782},
        { 1.2, 10.0, 0.0, 2609.784936867044, 0, 1.904394919838336e-05, 0},
        { 1.2, 14.0, 0.0, 122690.4873454286, 0, 2.902060692576643e-07, 0},
        { 1.2, 20.0, 10.0, -37452017.91168936, -13917587.22151363,
                        -3.821534367487143e-10, 4.083211255351664e-10},
        { 1.2, 9.0, 9.0, -621.7335051293694,  618.1455736670332,
                        -4.480795479964915e-05, -3.489034389148745e-08}
    };

    for (auto& i : c) {
        const Real nu = i[0];
        const std::complex<Real> z = std::complex<Real>(i[1], i[2]);
        const std::complex<Real> expected_i = std::complex<Real>(i[3], i[4]);
        const std::complex<Real> expected_k = std::complex<Real>(i[5], i[6]);

        const Real tol_i = 5e4*QL_EPSILON*std::abs(expected_i);
        const Real tol_k = 1e6*QL_EPSILON*std::abs(expected_k);

        const std::complex<Real> calculated_i=modifiedBesselFunction_i(nu, z);
        const std::complex<Real> calculated_k=modifiedBesselFunction_k(nu, z);

        if (std::abs(expected_i - calculated_i) > tol_i) {
            BOOST_ERROR("failed to reproduce modified Bessel "
                       << "function of first kind"
                       << "\n order     : " << nu
                       << "\n argument  : " << z
                       << "\n calculated: " << calculated_i
                       << "\n expected  : " << expected_i);
        }
        if (   std::abs(expected_k) > 1e-4 // do not check small values
            && std::abs(expected_k - calculated_k) > tol_k) {
            BOOST_ERROR("failed to reproduce modified Bessel "
                       << "function of second kind"
                       << "\n order     : " << nu
                       << "\n argument  : " << z
                       << "\n diff      : " << calculated_k-expected_k
                       << "\n calculated: " << calculated_k
                       << "\n expected  : " << expected_k);
        }
    }
}

BOOST_AUTO_TEST_CASE(testModifiedBesselFunctionsNegativeIntegerOrder) {
    BOOST_TEST_MESSAGE("Testing modified Bessel functions at negative integer order...");

    // I_(-n) = I_n for integer n. The power series divides by Gamma(1+nu), which has a pole at
    // these orders, and used to return zero. Reference values are calculated with mpmath 1.3.0 at
    // 50 digits.
    Real r[][3] = {{-1.0, 2.0, 1.5906368546373291},
                   {-2.0, 2.0, 0.6889484476987382},
                   {-3.0, 0.5, 0.0026451119689902859},
                   {-5.0, 7.5, 48.241360395663654}};

    for (auto& i : r) {
        const Real nu = i[0];
        const Real x = i[1];
        const std::complex<Real> z(x, 0.5);
        BOOST_TEST_CONTEXT("order " << nu << ", argument " << x) {
            QL_CHECK_CLOSE_FRACTION(modifiedBesselFunction_i(nu, x), i[2], 1e-11);
            QL_CHECK_CLOSE_FRACTION(modifiedBesselFunction_i_exponentiallyWeighted(nu, x),
                                    i[2] * std::exp(-x), 1e-11);
            // the complex functions agree with the order of opposite sign
            const std::complex<Real> expected = modifiedBesselFunction_i(-nu, z);
            QL_CHECK_SMALL(std::abs(modifiedBesselFunction_i(nu, z) - expected),
                           1e-11 * std::abs(expected));
            const std::complex<Real> expected_weighted =
                modifiedBesselFunction_i_exponentiallyWeighted(-nu, z);
            QL_CHECK_SMALL(
                std::abs(modifiedBesselFunction_i_exponentiallyWeighted(nu, z) - expected_weighted),
                1e-11 * std::abs(expected_weighted));
        }
    }
}

BOOST_AUTO_TEST_CASE(testModifiedBesselFunctionsRegressionCases) {
    BOOST_TEST_MESSAGE(
        "Testing modified Bessel functions at integer order and large argument...");

    // Every reference point in testModifiedBesselFunctions sits outside the
    // two regimes below: the orders there are all non-integer and the largest
    // argument is 2. Reference values from boost::math::cyl_bessel_i/k.
    Real r[][4] = {
        // integer order: the I_(-nu) - I_nu quotient is 0/0 here
        { 0, 2, 2.279585302336067, 0.1138938727495334 },
        { 1, 2, 1.590636854637329, 0.1398658818165224 },
        { 2, 2, 0.6889484476987382, 0.2537597545660559 },
        { 5, 2, 0.009825679323131702, 9.431049100596468 },
        // large argument: the same quotient used to collapse to exactly zero
        { 0.5, 13, 48951.57328321644, 7.857058697340969e-07 },
        { 0.5, 14, 128223.8446632749, 2.785307663176792e-07 },
        { 2.3, 20, 38035457.61215977, 6.531642087006757e-10 },
        { 1.2, 30, 762821352844.8658, 2.183426121339329e-14 }
    };

    for (auto& i : r) {
        const Real nu = i[0];
        const Real x = i[1];
        const Real expected_i = i[2];
        const Real expected_k = i[3];

        // Unlike the check above this scales the second-kind tolerance by the
        // second-kind value: out here I is many orders of magnitude larger
        // than K, so a bound taken from max(I, K) would accept anything.
        const Real tol_i = 5e4 * QL_EPSILON * std::fabs(expected_i);
        const Real tol_k = 5e4 * QL_EPSILON * std::fabs(expected_k);

        const Real calculated_i = modifiedBesselFunction_i(nu, x);
        const Real calculated_k = modifiedBesselFunction_k(nu, x);

        if (std::fabs(expected_i - calculated_i) > tol_i) {
            BOOST_ERROR("failed to reproduce modified Bessel "
                        << "function of first kind"
                        << "\n order      : " << nu
                        << "\n argument   : " << x
                        << "\n calculated : " << calculated_i
                        << "\n expected   : " << expected_i);
        }
        if (std::fabs(expected_k - calculated_k) > tol_k) {
            BOOST_ERROR("failed to reproduce modified Bessel "
                        << "function of second kind"
                        << "\n order      : " << nu
                        << "\n argument   : " << x
                        << "\n calculated : " << calculated_k
                        << "\n expected   : " << expected_k);
        }
    }
}

BOOST_AUTO_TEST_CASE(testWeightedModifiedBesselFunctions) {
    BOOST_TEST_MESSAGE("Testing weighted modified Bessel functions...");
    for (Real nu = -5.0; nu <= 5.0; nu += 0.5) {
        for (Real x = 0.1; x <= 15.0; x += 0.5) {
            Real calculated_i = modifiedBesselFunction_i_exponentiallyWeighted(nu, x);
            Real expected_i = modifiedBesselFunction_i(nu, x) * exp(-x);
            Real calculated_k = modifiedBesselFunction_k_exponentiallyWeighted(nu, x);
            // Mirror the check above for the first kind rather than
            // inlining the old I_(-nu) - I_nu quotient: that expression is
            // 0/0 at integer order, so using it here made the test assert
            // the very failure it should catch.
            Real expected_k = modifiedBesselFunction_k(nu, x) * exp(-x);
            Real tol_i = std::max(QL_EPSILON, 1e3 * QL_EPSILON * std::fabs(expected_i) * std::max(exp(x), 1.0));
            Real tol_k = std::max(QL_EPSILON, 1e3 * QL_EPSILON * std::fabs(expected_k) * std::max(exp(x), 1.0));
            if (std::abs(expected_i - calculated_i) > tol_i) {
                BOOST_ERROR("failed to verify exponentially weighted"
                            << " modified Bessel function of first kind"
                            << "\n order      : " << nu
                            << "\n argument   : " << x
                            << "\n calculated : " << calculated_i
                            << "\n expected   : " << expected_i
                            << "\n tolerance  : " << tol_i
                            << "\n difference : " << (expected_i - calculated_i));
            }
            if (std::abs(expected_k - calculated_k) > tol_k) {
                BOOST_ERROR("failed to verify exponentially weighted"
                            << " modified Bessel function of second kind"
                            << "\n order      : " << nu
                            << "\n argument   : " << x
                            << "\n calculated : " << calculated_k
                            << "\n expected   : " << expected_k
                            << "\n tolerance  : " << tol_k
                            << "\n difference : " << (expected_k - calculated_k));
            }
        }
    }
    for (Real nu = -5.0; nu <= 5.0; nu += 0.5) {
        for (Real x = -5.0; x <= 5.0; x += 0.5) {
            for (Real y = -5.0; y <= 5.0; y += 0.5) {
                std::complex<Real> z(x, y);
                std::complex<Real> calculated_i =
                    modifiedBesselFunction_i_exponentiallyWeighted(nu, z);
                std::complex<Real> expected_i = modifiedBesselFunction_i(nu, z) * exp(-z);
                std::complex<Real> calculated_k =
                    modifiedBesselFunction_k_exponentiallyWeighted(nu, z);
                // As above, check against the unweighted function rather
                // than against the old I_(-nu) - I_nu quotient, which is
                // 0/0 at integer order.
                std::complex<Real> expected_k =
                    modifiedBesselFunction_k(nu, z) * exp(-z);
                Real tol_i = std::max(QL_EPSILON, 1e3 * QL_EPSILON * std::abs(calculated_i));
                Real tol_k = std::max(QL_EPSILON, 1e3 * QL_EPSILON * std::abs(calculated_k));
                if (std::abs(calculated_i - expected_i) > tol_i) {
                    BOOST_ERROR("failed to verify exponentially weighted"
                                << " modified Bessel function of first kind"
                                << "\n order      : " << nu
                                << "\n argument   : " << x
                                << "\n calculated : " << calculated_i
                                << "\n expected   : " << expected_i
                                << "\n tolerance  : " << tol_i
                                << "\n difference : " << (expected_i - calculated_i));
                }
                if (std::abs(expected_k - calculated_k) > tol_k) {
                    BOOST_ERROR("failed to verify exponentially weighted"
                                << " modified Bessel function of second kind"
                                << "\n order      : " << nu
                                << "\n argument   : " << x
                                << "\n calculated : " << calculated_k
                                << "\n expected   : " << expected_k
                                << "\n tolerance  : " << tol_k
                                << "\n difference : " << (expected_k - calculated_k));
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testExpm1) {
    BOOST_TEST_MESSAGE("Testing complex valued expm1...");

    const std::complex<Real> z = std::complex<Real>(1.2, 0.5);
    QL_CHECK_SMALL(std::abs(std::exp(z) - 1.0 - expm1(z)), 10*QL_EPSILON);

    const std::complex<Real> calculated = expm1(std::complex<Real>(5e-6, 5e-5));
    //scipy reference value
    const std::complex<Real> expected(4.998762493771078e-06,5.000024997979157e-05);
    const Real tol = std::max(2.2e-14, 100*QL_EPSILON);
    QL_CHECK_CLOSE_FRACTION(calculated.real(), expected.real(), tol);
    QL_CHECK_CLOSE_FRACTION(calculated.imag(), expected.imag(), tol);
}

BOOST_AUTO_TEST_CASE(testLog1p) {
    BOOST_TEST_MESSAGE("Testing complex valued log1p...");

    const std::complex<Real> z = std::complex<Real>(1.2, 0.57);
    QL_CHECK_SMALL(std::abs(std::log(1.0+z) - log1p(z)), 10*QL_EPSILON);

    const std::complex<Real> calculated = log1p(std::complex<Real>(5e-6, 5e-5));
    //scipy reference value
    const std::complex<Real> expected(5.0012374875401984e-06, 4.999974995958395e-05);
    const Real tol = std::max(2.2e-14, 100*QL_EPSILON);
    QL_CHECK_CLOSE_FRACTION(calculated.real(), expected.real(), tol);
    QL_CHECK_CLOSE_FRACTION(calculated.imag(), expected.imag(), tol);
}

BOOST_AUTO_TEST_CASE(testScaledComplementaryErrorFunction) {
    BOOST_TEST_MESSAGE("Testing the scaled complementary error function...");

    // reference values computed in 1200-digit decimal arithmetic, using
    // the Taylor series of erf for |x| <= 5 and the continued fraction
    // of erfc for x > 5, with erfcx(x) = 2 exp(x^2) - erfcx(-x) for x < 0.
    // The arguments are exactly representable or small enough that the
    // rounding of the input doesn't affect the reference.
    struct Case { Real x; Real expected; };
    const Case cases[] = {
        { 1e-10,     9.99999999887162038803e-01 },
        { 0.1,       8.96456979969126654950e-01 },
        { 0.46875,   6.32069689249556088129e-01 },
        { 0.5,       6.15690344192925897993e-01 },
        { 1.0,       4.27583576155806999175e-01 },
        { 2.0,       2.55395676310505748141e-01 },
        { 3.5,       1.55293655608894298759e-01 },
        { 4.0,       1.36999457625061382693e-01 },
        { 4.5,       1.22484804273841424438e-01 },
        { 10.0,      5.61409927438225875296e-02 },
        { 26.5,      2.12750466853711059367e-02 },
        { 100.0,     5.64161378298943302217e-03 },
        { 1e8,       5.64189583547756226626e-09 },
        { -0.1,      1.12364335419920946535e+00 },
        { -0.46875,  1.85940241687142204796e+00 },
        { -0.5,      1.95236048918255700180e+00 },
        { -1.0,      5.00898008076228329344e+00 },
        { -2.0,      1.08940904389977973210e+02 },
        { -4.0,      1.77722209040162861347e+07 },
        { -5.0,      1.44009798674661041260e+11 },
        { -10.0,     5.37623428363227121885e+43 },
        { -26.0,     7.65772493149056821864e+293 }
    };

    // The rational approximations are accurate to more than 18 digits,
    // so the error is dominated by roundoff; a sweep over 1254 points
    // in [-26, 1e9] showed errors below 2.1 ulp.
    const Real tol = 10*QL_EPSILON;

    for (const auto& c : cases) {
        const Real calculated = erfcx(c.x);
        if (std::fabs(calculated - c.expected) > tol*c.expected) {
            BOOST_ERROR("failed to reproduce erfcx reference value:"
                        << std::setprecision(17)
                        << "\n    x:          " << c.x
                        << "\n    calculated: " << calculated
                        << "\n    expected:   " << c.expected
                        << "\n    rel. error: "
                        << std::fabs(calculated - c.expected)/c.expected);
        }
    }

    // consistency with ErrorFunction where erfc doesn't lose accuracy
    const ErrorFunction errorFunction;
    for (Real x = -3.0; x <= 1.0; x += 0.125) {
        const Real expected = std::exp(x*x)*(1.0 - errorFunction(x));
        QL_CHECK_CLOSE_FRACTION(erfcx(x), expected, 1e-14);
    }

    // asymptotic expansion for large x:
    // x sqrt(pi) erfcx(x) = 1 - 1/(2x^2) + 3/(4x^4) - ...
    for (Real x : std::vector<Real>{ 1e3, 1e5, 1e7, 1e9 }) {
        const Real x2 = x*x;
        const Real expected = 1.0 - 1.0/(2.0*x2) + 3.0/(4.0*x2*x2);
        QL_CHECK_CLOSE_FRACTION(x*std::sqrt(M_PI)*erfcx(x), expected, tol);
    }

    // beyond the overflow threshold the largest real is returned
    BOOST_CHECK(erfcx(-30.0) == QL_MAX_REAL);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
