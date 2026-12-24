/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2003, 2004 Ferdinando Ametrano
 Copyright (C) 2003 StatPro Italia srl
 Copyright (C) 2005 Gary Kennedy
 Copyright (C) 2013 Fabien Le Floc'h
 Copyright (C) 2016 Klaus Spanderen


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
#include <algorithm>
#include <limits>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/math/distributions/binomialdistribution.hpp>
#include <ql/math/errorfunction.hpp>
#include <ql/math/distributions/bivariatenormaldistribution.hpp>
#include <ql/math/distributions/bivariatestudenttdistribution.hpp>
#include <ql/math/distributions/studenttdistribution.hpp>
#include <ql/math/distributions/chisquaredistribution.hpp>
#include <ql/math/distributions/poissondistribution.hpp>
#include <ql/math/randomnumbers/stochasticcollocationinvcdf.hpp>
#include <ql/math/comparison.hpp>
#include <boost/math/distributions/normal.hpp>
#include <boost/math/distributions/non_central_chi_squared.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(DistributionTests)

Real average = 1.0, sigma = 2.0;

Real gaussian(Real x) {
    Real normFact = sigma*std::sqrt(2*M_PI);
    Real dx = x-average;
    return std::exp(-dx*dx/(2.0*sigma*sigma))/normFact;
}

Real gaussianDerivative(Real x) {
    Real normFact = sigma*sigma*sigma*std::sqrt(2*M_PI);
    Real dx = x-average;
    return -dx*std::exp(-dx*dx/(2.0*sigma*sigma))/normFact;
}

struct BivariateTestData {
    Real a;
    Real b;
    Real rho;
    Real result;
};

template <class Bivariate>
void checkBivariate(const char* tag) {

    BivariateTestData values[] = {
        /* The data below are from
           "Option pricing formulas", E.G. Haug, McGraw-Hill 1998
           pag 193
        */
        {  0.0,  0.0,  0.0, 0.250000 },
        {  0.0,  0.0, -0.5, 0.166667 },
        {  0.0,  0.0,  0.5, 1.0/3    },
        {  0.0, -0.5,  0.0, 0.154269 },
        {  0.0, -0.5, -0.5, 0.081660 },
        {  0.0, -0.5,  0.5, 0.226878 },
        {  0.0,  0.5,  0.0, 0.345731 },
        {  0.0,  0.5, -0.5, 0.273122 },
        {  0.0,  0.5,  0.5, 0.418340 },

        { -0.5,  0.0,  0.0, 0.154269 },
        { -0.5,  0.0, -0.5, 0.081660 },
        { -0.5,  0.0,  0.5, 0.226878 },
        { -0.5, -0.5,  0.0, 0.095195 },
        { -0.5, -0.5, -0.5, 0.036298 },
        { -0.5, -0.5,  0.5, 0.163319 },
        { -0.5,  0.5,  0.0, 0.213342 },
        { -0.5,  0.5, -0.5, 0.145218 },
        { -0.5,  0.5,  0.5, 0.272239 },

        {  0.5,  0.0,  0.0, 0.345731 },
        {  0.5,  0.0, -0.5, 0.273122 },
        {  0.5,  0.0,  0.5, 0.418340 },
        {  0.5, -0.5,  0.0, 0.213342 },
        {  0.5, -0.5, -0.5, 0.145218 },
        {  0.5, -0.5,  0.5, 0.272239 },
        {  0.5,  0.5,  0.0, 0.478120 },
        {  0.5,  0.5, -0.5, 0.419223 },
        {  0.5,  0.5,  0.5, 0.546244 },

        // known analytical values
        {  0.0, 0.0, std::sqrt(1/2.0), 3.0/8},

        // {  0.0,  big,  any, 0.500000 },
        {  0.0,   30, -1.0, 0.500000 },
        {  0.0,   30,  0.0, 0.500000 },
        {  0.0,   30,  1.0, 0.500000 },

        // { big,  big,   any, 1.000000 },
        {  30,   30,  -1.0, 1.000000 },
        {  30,   30,   0.0, 1.000000 },
        {  30,   30,   1.0, 1.000000 },

        // {-big,  any,   any, 0.000000 }
        { -30, -1.0,  -1.0, 0.000000 },
        { -30,  0.0,  -1.0, 0.000000 },
        { -30,  1.0,  -1.0, 0.000000 },
        { -30, -1.0,   0.0, 0.000000 },
        { -30,  0.0,   0.0, 0.000000 },
        { -30,  1.0,   0.0, 0.000000 },
        { -30, -1.0,   1.0, 0.000000 },
        { -30,  0.0,   1.0, 0.000000 },
        { -30,  1.0,   1.0, 0.000000 }
    };

    for (Size i=0; i<std::size(values); i++) {
        Bivariate bcd(values[i].rho);
        Real value = bcd(values[i].a, values[i].b);

        Real tolerance = 1.0e-6;
        if (std::fabs(value-values[i].result) >= tolerance) {
            BOOST_ERROR(tag << " bivariate cumulative distribution\n"
                        << "    case: " << i+1 << "\n"
                        << std::fixed
                        << "    a:    " << values[i].a << "\n"
                        << "    b:    " << values[i].b << "\n"
                        << "    rho:  " << values[i].rho <<"\n"
                        << std::scientific
                        << "    tabulated value:  "
                        << values[i].result << "\n"
                        << "    result:           " << value);
        }
    }
}

template <class Bivariate>
void checkBivariateAtZero(const char* tag, Real tolerance) {

    /*
      BVN(0.0,0.0,rho) = 1/4 + arcsin(rho)/(2*M_PI)
      "Handbook of the Normal Distribution",
      J.K. Patel & C.B.Read, 2nd Ed, 1996
    */
    const Real rho[] = { 0.0, 0.1, 0.2, 0.3, 0.4, 0.5,
                         0.6, 0.7, 0.8, 0.9, 0.99999 };
    const Real x(0.0);
    const Real y(0.0);

    for (Real i : rho) {
        for (Integer sgn=-1; sgn < 2; sgn+=2) {
            Bivariate bvn(sgn * i);
            Real expected = 0.25 + std::asin(sgn * i) / (2 * M_PI);
            Real realised = bvn(x,y);

            if (std::fabs(realised-expected)>=tolerance) {
                BOOST_ERROR(tag << " bivariate cumulative distribution\n"
                            << std::scientific << "    rho: " << sgn * i << "\n"
                            << "    expected:  " << expected << "\n"
                            << "    realised:  " << realised << "\n"
                            << "    tolerance: " << tolerance);
            }
        }
    }
}

template <class Bivariate>
void checkBivariateTail(const char* tag, Real tolerance) {

    /* make sure numerical greeks are sensible, numerical error in
     * the tails can make garbage greeks for partial time barrier
     * option */
    Real x = -6.9;
    Real y = 6.9;
    Real corr = -0.999;
    Bivariate bvn(corr);
    for (int i = 0; i<10;i++) {
        Real cdf0 = bvn(x,y);
        y = y + tolerance;
        Real cdf1 = bvn(x,y);
        if (cdf0 > cdf1) {
            BOOST_ERROR(tag << " cdf must be decreasing in the tails\n"
                        << std::scientific
                        << "    cdf0: " << cdf0 << "\n"
                        << "    cdf1: " << cdf1 << "\n"
                        << "    x: " << x << "\n"
                        << "    y: " << y << "\n"
                        << "    rho: " << corr);
        }
    }
}

struct BivariateStudentTestData {
    Natural n;
    Real rho;
    Real x;
    Real y;
    Real result;
};

class InverseNonCentralChiSquared {
  public:
    InverseNonCentralChiSquared(Real df, Real ncp)
    : dist_(df, ncp) {}

    Real operator()(Real x) const {
        return boost::math::quantile(dist_, x);
    }
  private:
    const boost::math::non_central_chi_squared_distribution<Real> dist_;
};


BOOST_AUTO_TEST_CASE(testNormal) {

    BOOST_TEST_MESSAGE("Testing normal distributions...");

    InverseCumulativeNormal invCumStandardNormal;
    Real check = invCumStandardNormal(0.5);
    if (check != 0.0e0) {
        BOOST_ERROR("C++ inverse cumulative of the standard normal at 0.5 is "
                    << std::scientific << check
                    << "\n instead of zero: something is wrong!");
    }

    NormalDistribution normal(average,sigma);
    CumulativeNormalDistribution cum(average,sigma);
    InverseCumulativeNormal invCum(average,sigma);

    Size numberOfStandardDeviation = 6;
    Real xMin = average - numberOfStandardDeviation*sigma,
         xMax = average + numberOfStandardDeviation*sigma;
    Size N = 100001;
    Real h = (xMax-xMin)/(N-1);

    std::vector<Real> x(N), y(N), yd(N), temp(N), diff(N);

    Size i;
    for (i=0; i<N; i++)
        x[i] = xMin+h*i;
    std::transform(x.begin(), x.end(), y.begin(), gaussian);
    std::transform(x.begin(), x.end(), yd.begin(), gaussianDerivative);

    // check that normal = Gaussian
    std::transform(x.begin(), x.end(), temp.begin(), normal);
    std::transform(y.begin(), y.end(), temp.begin(), diff.begin(), std::minus<>());
    Real e = norm(diff.begin(), diff.end(), h);
    if (e > 1.0e-16) {
        BOOST_ERROR("norm of C++ NormalDistribution minus analytic Gaussian: "
                    << std::scientific << e << "\n"
                    << "tolerance exceeded");
    }

    // check that invCum . cum = identity
    std::transform(x.begin(), x.end(), temp.begin(), cum);
    std::transform(temp.begin(), temp.end(), temp.begin(), invCum);
    std::transform(x.begin(), x.end(), temp.begin(), diff.begin(), std::minus<>());
    e = norm(diff.begin(), diff.end(), h);
    if (e > 1.0e-7) {
        BOOST_ERROR("norm of invCum . cum minus identity: "
                    << std::scientific << e << "\n"
                    << "tolerance exceeded");
    }

    MaddockInverseCumulativeNormal mInvCum(average, sigma);
    std::transform(x.begin(), x.end(), diff.begin(),
                   [&](Real x) -> Real {
                       return x - mInvCum(cum(x));
                   });

    e = norm(diff.begin(), diff.end(), h);
    if (e > 1.0e-7) {
        BOOST_ERROR("norm of MaddockInvCum . cum minus identity: "
                    << std::scientific << e << "\n"
                    << "tolerance exceeded");
    }

    // check that cum.derivative = Gaussian
    for (i=0; i<x.size(); i++)
        temp[i] = cum.derivative(x[i]);
    std::transform(y.begin(), y.end(), temp.begin(), diff.begin(), std::minus<>());
    e = norm(diff.begin(), diff.end(), h);
    if (e > 1.0e-16) {
        BOOST_ERROR(
            "norm of C++ Cumulative.derivative minus analytic Gaussian: "
            << std::scientific << e << "\n"
            << "tolerance exceeded");
    }

    // check that normal.derivative = gaussianDerivative
    for (i=0; i<x.size(); i++)
        temp[i] = normal.derivative(x[i]);
    std::transform(yd.begin(), yd.end(), temp.begin(), diff.begin(), std::minus<>());
    e = norm(diff.begin(), diff.end(), h);
    if (e > 1.0e-16) {
        BOOST_ERROR("norm of C++ Normal.derivative minus analytic derivative: "
                    << std::scientific << e << "\n"
                    << "tolerance exceeded");
    }
}

BOOST_AUTO_TEST_CASE(testInverseCumulativeNormal) {

    BOOST_TEST_MESSAGE("Testing inverse cumulative normal distribution...");

    InverseCumulativeNormal invCum;
    BOOST_CHECK(std::isfinite(invCum(0.0)));
    BOOST_CHECK(std::isfinite(invCum(1.0)));
    BOOST_CHECK(std::isfinite(invCum(QL_EPSILON)));
    BOOST_CHECK(std::isfinite(invCum(1.0 - QL_EPSILON)));
    BOOST_CHECK(invCum(0.0) < 0.0);
    BOOST_CHECK(invCum(1.0) > 0.0);
    QL_CHECK_CLOSE(invCum(0.02425), -1.972961049,
                      1.0e-6);
    QL_CHECK_CLOSE(invCum(0.97575), 1.972961049,
                      1.0e-6);
    QL_CHECK_CLOSE(invCum(0.1), -invCum(0.9), 1.0e-12);

    // Values sufficiently close to the endpoints are recovered as finite
    // sentinels; values outside that recovery tolerance are rejected.
    BOOST_CHECK_EQUAL(invCum(-0.5 * QL_EPSILON), QL_MIN_REAL);
    BOOST_CHECK_EXCEPTION(invCum(-2.0 * QL_EPSILON), Error,
        ExpectedErrorMessage("undefined: must be 0 < x < 1"));
    BOOST_CHECK_EXCEPTION(invCum(1.0 + 100.0 * QL_EPSILON), Error,
        ExpectedErrorMessage("undefined: must be 0 < x < 1"));

    const Real probabilities[] = { 1.0e-6, 0.01, 0.1, 0.5, 0.9, 0.99,
                                   1.0 - 1.0e-6 };
    Real previous = -QL_MAX_REAL;
    for (Real probability : probabilities) {
        const Real value = invCum(probability);
        BOOST_CHECK(value > previous);
        previous = value;
    }

    InverseCumulativeNormal shiftedInvCum(3.0, 2.0);
    for (Real probability : probabilities) {
        QL_CHECK_CLOSE(shiftedInvCum(probability),
                          3.0 + 2.0 * invCum(probability),
                          1.0e-12);
    }

    BOOST_CHECK_EXCEPTION(invCum(-1.0e-8), Error,
        ExpectedErrorMessage("undefined: must be 0 < x < 1"));
    BOOST_CHECK_EXCEPTION(invCum(1.0 + 1.0e-4), Error,
        ExpectedErrorMessage("undefined: must be 0 < x < 1"));
    BOOST_CHECK_EXCEPTION(InverseCumulativeNormal(0.0, -1.0), Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));
    BOOST_CHECK_EXCEPTION(InverseCumulativeNormal(0.0,
                                              std::numeric_limits<Real>::quiet_NaN()),
                      Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));
}

BOOST_AUTO_TEST_CASE(testMoroInverseCumulativeNormal) {

    BOOST_TEST_MESSAGE("Testing Moro inverse cumulative normal distribution...");

    InverseCumulativeNormal invCum;
    MoroInverseCumulativeNormal moroInvCum;
    const boost::math::normal_distribution<Real> standardNormal;
    BOOST_CHECK(std::isfinite(moroInvCum(QL_EPSILON)));
    BOOST_CHECK(std::isfinite(moroInvCum(1.0 - QL_EPSILON)));
    BOOST_CHECK_EXCEPTION(moroInvCum(0.0), Error,
        ExpectedErrorMessage("must be 0<x<1"));
    BOOST_CHECK_EXCEPTION(moroInvCum(1.0), Error,
        ExpectedErrorMessage("must be 0<x<1"));
    BOOST_CHECK_EXCEPTION(moroInvCum(-1.0e-8), Error,
        ExpectedErrorMessage("must be 0<x<1"));
    BOOST_CHECK_EXCEPTION(moroInvCum(1.0 + 1.0e-8), Error,
        ExpectedErrorMessage("must be 0<x<1"));

    // Moro switches from its tail approximation to the central approximation
    // at |p - 0.5| = 0.42, corresponding to p = 0.08 and p = 0.92.
    const Real moroBoundaryProbabilities[] = { 0.08, 0.080001,
                                                0.919999, 0.92 };
    for (Real probability : moroBoundaryProbabilities) {
        BOOST_CHECK(std::isfinite(moroInvCum(probability)));
        // Acklam provides a more accurate independent reference here.
        QL_CHECK_CLOSE(moroInvCum(probability), invCum(probability), 1.0e-3);
        // Boost.Math provides a second independent reference for the tails.
        QL_CHECK_CLOSE(moroInvCum(probability),
                          boost::math::quantile(standardNormal, probability),
                          1.0e-3);
    }

    // The two approximations should not introduce a visible jump at the switch.
    QL_CHECK_SMALL(
        std::fabs((moroInvCum(0.080001) - moroInvCum(0.08)) -
                  (invCum(0.080001) - invCum(0.08))),
        1.0e-4); // absolute continuity tolerance
    QL_CHECK_SMALL(
        std::fabs((moroInvCum(0.92) - moroInvCum(0.919999)) -
                  (invCum(0.92) - invCum(0.919999))),
        1.0e-4); // absolute continuity tolerance
    BOOST_CHECK_EXCEPTION(MoroInverseCumulativeNormal(0.0, -1.0), Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));
    BOOST_CHECK_EXCEPTION(MoroInverseCumulativeNormal(
                          0.0, std::numeric_limits<Real>::quiet_NaN()), Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));
}

BOOST_AUTO_TEST_CASE(testMaddockNormalDistributions) {

    BOOST_TEST_MESSAGE("Testing Maddock normal distributions...");

    MaddockInverseCumulativeNormal maddockInvCum;
    MaddockCumulativeNormal maddockCum;
    // Use Boost.Math independently to check the Boost-backed wrappers.
    const boost::math::normal_distribution<Real> standardNormal;
    const Real probabilities[] = { 1.0e-10, 1.0e-6, 0.01, 0.1, 0.5, 0.9,
                                   0.99, 1.0 - 1.0e-6, 1.0 - 1.0e-10 };
    for (Real probability : probabilities) {
        // Check inverse-CDF accuracy against Boost and the CDF/inverse round trip.
        QL_CHECK_CLOSE(maddockInvCum(probability),
                          boost::math::quantile(standardNormal, probability),
                          1.0e-10);
        QL_CHECK_CLOSE(maddockCum(maddockInvCum(probability)), probability,
                          1.0e-10);
    }
    // Verify the location-scale transformation against an independent Boost
    // distribution, in addition to the standard-normal round-trip checks.
    MaddockInverseCumulativeNormal shiftedMaddockInvCum(3.0, 2.0);
    MaddockCumulativeNormal shiftedMaddockCum(3.0, 2.0);
    const boost::math::normal_distribution<Real> shiftedStandardNormal(3.0, 2.0);
    for (Real probability : probabilities) {
        // Check the inverse location-scale transformation against Boost.
        QL_CHECK_CLOSE(shiftedMaddockInvCum(probability),
                          boost::math::quantile(shiftedStandardNormal, probability),
                          1.0e-10);
        // Check the corresponding transformed CDF round trip.
        QL_CHECK_CLOSE(shiftedMaddockCum(3.0 + 2.0 *
                                            maddockInvCum(probability)),
                          probability, 1.0e-10);
    }
    // Boost.Math throws at exact inverse-CDF endpoints.
    BOOST_CHECK_THROW(maddockInvCum(0.0), std::exception);
    BOOST_CHECK_THROW(maddockInvCum(1.0), std::exception);
    QL_CHECK_CLOSE(maddockCum(0.0), 0.5, 1.0e-12);
    BOOST_CHECK(maddockCum(-1.0) < 0.5);
    BOOST_CHECK(maddockCum(1.0) > 0.5);
    BOOST_CHECK_EXCEPTION(MaddockInverseCumulativeNormal(0.0, -1.0), Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));
    BOOST_CHECK_EXCEPTION(MaddockCumulativeNormal(0.0, -1.0), Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));
    BOOST_CHECK_EXCEPTION(MaddockInverseCumulativeNormal(
                          0.0, std::numeric_limits<Real>::quiet_NaN()), Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));
    BOOST_CHECK_EXCEPTION(MaddockCumulativeNormal(
                          0.0, std::numeric_limits<Real>::quiet_NaN()), Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));
}

BOOST_AUTO_TEST_CASE(testCumulativeNormal) {

    BOOST_TEST_MESSAGE("Testing cumulative normal distribution tails...");

    const Real infinity = std::numeric_limits<Real>::infinity();

    CumulativeNormalDistribution cumulative;
    BOOST_CHECK_EQUAL(cumulative(-infinity), 0.0);
    BOOST_CHECK_EQUAL(cumulative(infinity), 1.0);
    const boost::math::normal_distribution<Real> standardNormal;
    Real previous = 0.0;
    // Probe both sides of the direct/asymptotic CDF switch at probability 1e-8.
    const Real cdfSwitch = boost::math::quantile(standardNormal, 1.0e-8);
    for (Real x : { Real(cdfSwitch - 1.0e-6), cdfSwitch, Real(cdfSwitch + 1.0e-6) }) {
        QL_CHECK_SMALL(cumulative(x) - boost::math::cdf(standardNormal, x),
                          1.0e-14);
    }
    for (Real x : { -6.0, -10.0, -20.0 }) {
        // The asymptotic implementation is less accurate than Boost here,
        // but remains within this relative tolerance in the lower tail.
        QL_CHECK_CLOSE(cumulative(x), boost::math::cdf(standardNormal, x),
                          1.0e-5);
    }
    for (Real x : { -20.0, -10.0, -6.0, -1.0, 0.0, 1.0, 6.0, 10.0, 20.0 }) {
        const Real value = cumulative(x);
        BOOST_CHECK(value >= previous);
        BOOST_CHECK(value >= 0.0);
        BOOST_CHECK(value <= 1.0);
        previous = value;
    }
    for (Real x : { 6.0, 10.0, 20.0 }) {
        QL_CHECK_SMALL(cumulative(x) - boost::math::cdf(standardNormal, x),
                          1.0e-14);
    }

    NormalDistribution shiftedNormal(3.0, 2.0);
    CumulativeNormalDistribution shiftedCumulative(3.0, 2.0);
    NormalDistribution standardDensity;
    for (Real x : { 1.0, 3.0, 5.0 }) {
        const Real standardValue = (x - 3.0) / 2.0;
        QL_CHECK_CLOSE(shiftedNormal(x), standardDensity(standardValue) / 2.0,
                          1.0e-12);
        QL_CHECK_CLOSE(shiftedCumulative(x), cumulative(standardValue),
                          1.0e-12);
    }

    BOOST_CHECK_EXCEPTION(NormalDistribution(0.0, 0.0), Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));
    BOOST_CHECK_EXCEPTION(NormalDistribution(0.0, -1.0), Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));
    BOOST_CHECK_EXCEPTION(CumulativeNormalDistribution(0.0, 0.0), Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));
    BOOST_CHECK_EXCEPTION(CumulativeNormalDistribution(0.0, -1.0), Error,
        ExpectedErrorMessage("sigma must be greater than 0.0"));

    NormalDistribution normal;
    BOOST_CHECK_EQUAL(normal.derivative(QL_MAX_REAL), 0.0);
    BOOST_CHECK_EQUAL(normal.derivative(-QL_MAX_REAL), 0.0);
    BOOST_CHECK_EQUAL(normal.derivative(infinity), 0.0);
    BOOST_CHECK_EQUAL(normal.derivative(-infinity), 0.0);
}

BOOST_AUTO_TEST_CASE(testBivariate) {

    BOOST_TEST_MESSAGE("Testing bivariate cumulative normal distribution...");

    checkBivariateAtZero<BivariateCumulativeNormalDistributionDr78>(
                                                      "Drezner 1978", 1.0e-6);
    checkBivariate<BivariateCumulativeNormalDistributionDr78>("Drezner 1978");

    // due to relative low accuracy of Dr78, it does not pass with a
    // smaller perturbation
    checkBivariateTail<BivariateCumulativeNormalDistributionDr78>(
                                                        "Drezner 1978", 1.0e-5);

    checkBivariateAtZero<BivariateCumulativeNormalDistributionWe04DP>(
                                                        "West 2004", 1.0e-15);
    checkBivariate<BivariateCumulativeNormalDistributionWe04DP>("West 2004");

    checkBivariateTail<BivariateCumulativeNormalDistributionWe04DP>(
                                                        "West 2004", 1.0e-6);
    checkBivariateTail<BivariateCumulativeNormalDistributionWe04DP>(
                                                        "West 2004", 1.0e-8);
}

BOOST_AUTO_TEST_CASE(testBivariateDr78DegenerateCorrelations) {
    BOOST_TEST_MESSAGE("Testing Drezner bivariate normal at degenerate correlations...");

    const Real arguments[][2] = {
        {0.1, 0.0}, {-0.5, 0.3}, {0.5, 0.5}, {-0.5, -0.5}, {0.0, 0.0},
        {0.5, -0.5}, {0.3, 0.5}, {0.5, 0.3}, {5.6e-17, 0.766}, {-0.766, -1e-9}
    };
    CumulativeNormalDistribution normal;
    for (Real rho : {-1.0, 1.0}) {
        BivariateCumulativeNormalDistributionDr78 drezner(rho);
        for (const auto& argumentsPair : arguments) {
            Real a = argumentsPair[0], b = argumentsPair[1];
            BOOST_TEST_CONTEXT("a = " << a << ", b = " << b << ", rho = " << rho) {
                // At rho = 1, Y = X; at rho = -1, Y = -X.
                Real expected = rho == 1.0 ? normal(std::min(a, b)) :
                    std::max<Real>(0.0, normal(a) + normal(b) - 1.0);
                Real calculated = std::numeric_limits<Real>::quiet_NaN();
                BOOST_CHECK_NO_THROW(calculated = drezner(a, b));
                BOOST_CHECK(std::isfinite(calculated));
                QL_CHECK_SMALL(calculated - expected, 1e-15);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testBivariateDr78NearZero) {
    BOOST_TEST_MESSAGE("Testing Drezner bivariate normal continuity near zero...");

    // Dr78's quadrature is only accurate to about 1e-6.
    const Real tolerance = 1e-6;
    for (Real rho : {-0.707, 0.707}) {
        BivariateCumulativeNormalDistributionDr78 drezner(rho);
        BivariateCumulativeNormalDistributionWe04DP west(rho);
        for (Real tiny : {5.6e-17, 1e-9, 3e-9}) {
            for (Real a : {Real(-tiny), tiny}) {
                for (Real b : {-1.0, -0.766, 0.766, 1.0}) {
                    BOOST_TEST_CONTEXT("a = " << a << ", b = " << b << ", rho = " << rho) {
                        Real calculated = std::numeric_limits<Real>::quiet_NaN();
                        Real swapped = std::numeric_limits<Real>::quiet_NaN();
                        BOOST_CHECK_NO_THROW(calculated = drezner(a, b));
                        BOOST_CHECK_NO_THROW(swapped = drezner(b, a));
                        BOOST_CHECK(std::isfinite(calculated));
                        BOOST_CHECK(std::isfinite(swapped));
                        QL_CHECK_SMALL(calculated - west(a, b), tolerance);
                        QL_CHECK_SMALL(swapped - west(b, a), tolerance);
                        QL_CHECK_SMALL(calculated - drezner(0.0, b), tolerance);
                        QL_CHECK_SMALL(swapped - drezner(b, 0.0), tolerance);
                        QL_CHECK_SMALL(calculated - swapped, 1e-15);
                    }
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testBivariateDr78NearDegenerateCorrelations) {
    BOOST_TEST_MESSAGE("Testing Drezner bivariate normal near degenerate correlations...");

    // Dr78's quadrature is only accurate to about 1e-6.
    const Real tolerance = 1e-6;
    const Real nearOne = std::nextafter(Real(1.0), Real(0.0));
    const Real a = 0.0001;
    for (Real rho : {Real(-nearOne), nearOne}) {
        const Real b = rho > 0.0 ? a : -a;
        BivariateCumulativeNormalDistributionDr78 drezner(rho);
        BivariateCumulativeNormalDistributionWe04DP west(rho);
        BOOST_TEST_CONTEXT("a = " << a << ", b = " << b << ", rho = " << rho) {
            Real calculated = std::numeric_limits<Real>::quiet_NaN();
            Real swapped = std::numeric_limits<Real>::quiet_NaN();
            BOOST_CHECK_NO_THROW(calculated = drezner(a, b));
            BOOST_CHECK_NO_THROW(swapped = drezner(b, a));
            BOOST_CHECK(std::isfinite(calculated));
            BOOST_CHECK(std::isfinite(swapped));
            QL_CHECK_SMALL(calculated - west(a, b), tolerance);
            QL_CHECK_SMALL(swapped - west(b, a), tolerance);
            QL_CHECK_SMALL(calculated - swapped, 1e-15);
        }
    }
}

BOOST_AUTO_TEST_CASE(testBinomialDistribution) {
    BOOST_TEST_MESSAGE("Testing binomial distributions...");

    QL_CHECK_CLOSE(binomialCoefficientLn(5, 2), std::log(10.0), 1.0e-12);
    BOOST_CHECK_EQUAL(binomialCoefficient(5, 2), 10.0);
    BOOST_CHECK_EQUAL(binomialCoefficient(5, 0), 1.0);
    BOOST_CHECK_EXCEPTION(
        binomialCoefficientLn(2, 3), Error,
        ExpectedErrorMessage("n<k not allowed"));

    BinomialDistribution pmf(0.25, 4);
    QL_CHECK_CLOSE(pmf(0), std::pow(0.75, 4), 1.0e-12);
    QL_CHECK_CLOSE(pmf(2), 6.0 * std::pow(0.25, 2) * std::pow(0.75, 2), 1.0e-12);
    BOOST_CHECK_EQUAL(pmf(5), 0.0);

    BinomialDistribution zeroP(0.0, 4);
    BOOST_CHECK_EQUAL(zeroP(0), 1.0);
    BOOST_CHECK_EQUAL(zeroP(1), 0.0);
    BinomialDistribution oneP(1.0, 4);
    BOOST_CHECK_EQUAL(oneP(3), 0.0);
    BOOST_CHECK_EQUAL(oneP(4), 1.0);
    BOOST_CHECK_EXCEPTION(
        BinomialDistribution(-0.1, 4), Error,
        ExpectedErrorMessage("negative p not allowed"));
    BOOST_CHECK_EXCEPTION(
        BinomialDistribution(1.1, 4), Error,
        ExpectedErrorMessage("p>1.0 not allowed"));

    CumulativeBinomialDistribution cdf(0.25, 4);
    QL_CHECK_CLOSE(cdf(2), pmf(0) + pmf(1) + pmf(2), 1.0e-12);
    BOOST_CHECK_EQUAL(cdf(4), 1.0);
    CumulativeBinomialDistribution zeroPCdf(0.0, 4);
    BOOST_CHECK_EQUAL(zeroPCdf(0), 1.0);
    CumulativeBinomialDistribution onePCdf(1.0, 4);
    BOOST_CHECK_EQUAL(onePCdf(3), 0.0);
    BOOST_CHECK_EXCEPTION(
        CumulativeBinomialDistribution(-0.1, 4), Error,
        ExpectedErrorMessage("negative p not allowed"));
    BOOST_CHECK_EXCEPTION(
        CumulativeBinomialDistribution(1.1, 4), Error,
        ExpectedErrorMessage("p>1.0 not allowed"));

    Real upper = PeizerPrattMethod2Inversion(1.0, 5);
    Real lower = PeizerPrattMethod2Inversion(-1.0, 5);
    QL_CHECK_CLOSE(upper + lower, 1.0, 1.0e-12);
    BOOST_CHECK_EQUAL(PeizerPrattMethod2Inversion(0.0, 5), 0.5);
    BOOST_CHECK_EXCEPTION(
        PeizerPrattMethod2Inversion(0.0, 4), Error,
        ExpectedErrorMessage("n must be an odd number"));

    QL_CHECK_CLOSE(std::exp(PeizerPrattMethod2LogInversion(1.0, 5)), upper, 1.0e-12);
    QL_CHECK_CLOSE(std::exp(PeizerPrattMethod2LogInversion(-1.0, 5)), lower, 1.0e-12);

    // z this large underflows the probability. The log inversion stays finite.
    BOOST_CHECK_EQUAL(PeizerPrattMethod2Inversion(1000.0, 5), 1.0);
    BOOST_CHECK(std::isfinite(PeizerPrattMethod2LogInversion(-1000.0, 5)));
}

BOOST_AUTO_TEST_CASE(testPoisson) {

    BOOST_TEST_MESSAGE("Testing Poisson distribution...");

    for (Real mean=0.0; mean<=10.0; mean+=0.5) {
        BigNatural i = 0;
        PoissonDistribution pdf(mean);
        Real calculated = pdf(i);
        Real logHelper = -mean;
        Real expected = std::exp(logHelper);
        Real error = std::fabs(calculated-expected);
        if (error > 1.0e-16)
            BOOST_ERROR("Poisson pdf(" << mean << ")(" << i << ")\n"
                        << std::setprecision(16)
                        << "    calculated: " << calculated << "\n"
                        << "    expected:   " << expected << "\n"
                        << "    error:      " << error);

        for (i=1; i<25; i++) {
            calculated = pdf(i);
            if (mean == 0.0) {
                expected = 0.0;
            } else {
                logHelper = logHelper+std::log(mean)-std::log(Real(i));
                expected = std::exp(logHelper);
            }
            error = std::fabs(calculated-expected);
            if (error>1.0e-13)
                BOOST_ERROR("Poisson pdf(" << mean << ")(" << i << ")\n"
                            << std::setprecision(13)
                            << "    calculated: " << calculated << "\n"
                            << "    expected:   " << expected << "\n"
                            << "    error:      " << error);
        }
    }
}

BOOST_AUTO_TEST_CASE(testCumulativePoisson) {

    BOOST_TEST_MESSAGE("Testing cumulative Poisson distribution...");

    for (Real mean=0.0; mean<=10.0; mean+=0.5) {
        BigNatural i = 0;
        CumulativePoissonDistribution cdf(mean);
        Real cumCalculated = cdf(i);
        Real logHelper = -mean;
        Real cumExpected = std::exp(logHelper);
        Real error = std::fabs(cumCalculated-cumExpected);
        if (error>1.0e-13)
            BOOST_ERROR("Poisson cdf(" << mean << ")(" << i << ")\n"
                        << std::setprecision(13)
                        << "    calculated: " << cumCalculated << "\n"
                        << "    expected:   " << cumExpected << "\n"
                        << "    error:      " << error);
        for (i=1; i<25; i++) {
            cumCalculated = cdf(i);
            if (mean == 0.0) {
                cumExpected = 1.0;
            } else {
                logHelper = logHelper+std::log(mean)-std::log(Real(i));
                cumExpected += std::exp(logHelper);
            }
            error = std::fabs(cumCalculated-cumExpected);
            if (error>1.0e-12)
                BOOST_ERROR("Poisson cdf(" << mean << ")(" << i << ")\n"
                            << std::setprecision(12)
                            << "    calculated: " << cumCalculated << "\n"
                            << "    expected:   " << cumExpected << "\n"
                            << "    error:      " << error);
        }
    }
}

BOOST_AUTO_TEST_CASE(testInverseCumulativePoisson) {

    BOOST_TEST_MESSAGE("Testing inverse cumulative Poisson distribution...");

    InverseCumulativePoisson icp(1.0);

    Real data[] = { 0.2,
                    0.5,
                    0.9,
                    0.98,
                    0.99,
                    0.999,
                    0.9999,
                    0.99995,
                    0.99999,
                    0.999999,
                    0.9999999,
                    0.99999999
    };

    for (Size i=0; i<std::size(data); i++) {
        if (!close(icp(data[i]), static_cast<Real>(i))) {
            BOOST_ERROR(std::setprecision(8)
                        << "failed to reproduce known value for x = "
                        << data[i] << "\n"
                        << "    calculated: " << icp(data[i]) << "\n"
                        << "    expected:   " << Real(i));
        }
    }

    BOOST_CHECK_EQUAL(icp(0.0), 0.0);
    BOOST_CHECK_EQUAL(icp(1.0), QL_MAX_REAL);

    InverseCumulativePoisson icp4(4.0);
    Real previous = -1.0;
    for (Real probability : {0.1, 0.5, 0.9, 0.99}) {
        Real calculated = icp4(probability);
        BOOST_CHECK_GT(calculated, previous);
        previous = calculated;
    }
}

BOOST_AUTO_TEST_CASE(testInverseCumulativePoissonLargeMean) {
    BOOST_TEST_MESSAGE("Testing inverse cumulative Poisson distribution "
                       "at large means and tails...");

    const struct {
        Real lambda, probability;
        BigNatural expected;
    } cases[] = {
        // Quantiles from mpmath using Q(k+1, lambda), at least 50 digits, and exact double inputs.
        {100, 0.999999999, 166},
        {130, 0.999, 167},
        {150, 0.5, 150},
        {150, std::nextafter(0.5, 1.0), 150},
        {150, 0.9, 166},
        {200, 0.5, 200},
        {200, 0.9, 218},
        {500, 0.5, 500},
        {800, 0.5, 800},
        {1000, 0.5, 1000},
        {1000, 1.0e-10, 806},
        {1000, std::nextafter(1.0, 0.0), 1270},
        {100000, 0.5, 100000},
        {20, std::nextafter(1.0, 0.0), 67},
        {5, 0.3, 4}
    };

    for (const auto& data : cases) {
        BOOST_TEST_CONTEXT("lambda = " << data.lambda << ", p = "
                           << std::setprecision(17) << data.probability) {
            Real calculated = InverseCumulativePoisson(data.lambda)(data.probability);
            BOOST_CHECK_EQUAL(calculated, Real(data.expected));

            // Larger means can exceed the CDF's iteration limit.
            if (data.lambda >= 100 && data.lambda <= 150) {
                CumulativePoissonDistribution cdf(data.lambda);
                auto k = static_cast<BigNatural>(calculated);
                Real cumulative = cdf(k);
                Real previous = k > 0 ? Real(cdf(k-1)) : Real(0.0);
                if (std::fabs(cumulative-data.probability) > 1.0e-12 ||
                    std::fabs(previous-data.probability) > 1.0e-12) {
                    BOOST_CHECK_GE(cumulative, data.probability);
                    if (k > 0)
                        BOOST_CHECK_LT(previous, data.probability);
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testInverseCumulativePoissonIndexRange) {
    BOOST_TEST_MESSAGE("Testing inverse cumulative Poisson distribution "
                       "beyond the supported index range...");

    const Real naturalMax = Real((std::numeric_limits<Natural>::max)());  // NOLINT(readability-redundant-parentheses)
    // Means whose indices cannot be represented are rejected instead of converted.
    for (Real lambda : std::vector<Real>{std::numeric_limits<Real>::infinity(),
                        std::ldexp(Real(1.0), std::numeric_limits<Natural>::digits),
                        std::ldexp(Real(1.0), std::numeric_limits<BigNatural>::digits)}) {
        InverseCumulativePoisson inverse(lambda);
        BOOST_CHECK_EXCEPTION(inverse(0.9), Error,
                              ExpectedErrorMessage("exceeds the supported index range"));
    }
    const Real nearOne = 1.0 - QL_EPSILON/2.0;
    // Below the limit, but the upper-tail scan would pass it before stopping.
    for (Real lambda : {naturalMax - 1.0, naturalMax - 1.0e5}) {
        InverseCumulativePoisson inverse(lambda);
        BOOST_CHECK_EXCEPTION(inverse(nearOne), Error,
                              ExpectedErrorMessage("exceeds the supported index range"));
    }

    // Higher-precision Real types need more than 13 standard deviations.
    if (QL_EPSILON < std::numeric_limits<double>::epsilon()) {  // NOLINT(misc-redundant-expression)
        InverseCumulativePoisson inverse(naturalMax - 13.0*std::sqrt(naturalMax));
        BOOST_CHECK_EXCEPTION(inverse(nearOne), Error,
                              ExpectedErrorMessage("exceeds the supported index range"));
    }
}

BOOST_AUTO_TEST_CASE(testPoissonInvalidParameters) {
    BOOST_TEST_MESSAGE("Testing Poisson distribution with invalid parameters...");
    BOOST_CHECK_EXCEPTION(
        PoissonDistribution(-1.0), Error,
        ExpectedErrorMessage("mu must be non negative"));
    BOOST_CHECK_EXCEPTION(
        (PoissonDistribution(std::numeric_limits<Real>::quiet_NaN())), Error,
        ExpectedErrorMessage("mu must be non negative"));
    BOOST_CHECK_EXCEPTION(
        InverseCumulativePoisson(0.0), Error,
        ExpectedErrorMessage("lambda must be positive"));
    BOOST_CHECK_EXCEPTION(
        InverseCumulativePoisson(-1.0), Error,
        ExpectedErrorMessage("lambda must be positive"));

    InverseCumulativePoisson inverse;
    BOOST_CHECK_EXCEPTION(
        inverse(-0.1), Error,
        ExpectedErrorMessage("only defined on the interval [0,1]"));
    BOOST_CHECK_EXCEPTION(
        inverse(1.1), Error,
        ExpectedErrorMessage("only defined on the interval [0,1]"));
    BOOST_CHECK_EXCEPTION(
        inverse(std::numeric_limits<Real>::quiet_NaN()), Error,
        ExpectedErrorMessage("only defined on the interval [0,1]"));
}

BOOST_AUTO_TEST_CASE(testInverseCumulativeStudent) {

    BOOST_TEST_MESSAGE("Testing inverse cumulative Student t distribution...");

    Real probabilities[] = { 1.0e-12, 1.0e-9, 1.0e-6, 1.0e-4,
                             0.001, 0.01, 0.10, 0.25, 0.50, 0.75,
                             0.90, 0.99, 0.999, 1.0 - 1.0e-4,
                             1.0 - 1.0e-6, 1.0 - 1.0e-9,
                             1.0 - 1.0e-12 };

    InverseCumulativeStudent inverseCauchy(1);
    for (Real p : probabilities) {
        Real calculated = inverseCauchy(p);
        Real expected;
        if (p < 0.5)
            expected = -1.0 / std::tan(M_PI * p);
        else if (p > 0.5)
            expected = 1.0 / std::tan(M_PI * (1.0 - p));
        else
            expected = 0.0;
        Real error = std::fabs(calculated - expected);
        Real tolerance = 1.0e-10 * std::max(1.0, std::fabs(expected));
        if (error > tolerance)
            BOOST_ERROR("Failed to reproduce inverse cumulative Cauchy value:"
                        << "\n    probability: " << p
                        << "\n    calculated:  " << calculated
                        << "\n    expected:    " << expected
                        << "\n    error:       " << error);
    }

    InverseCumulativeStudent inverseStudent2(2);
    for (Real p : probabilities) {
        Real calculated = inverseStudent2(p);
        Real expected = (2.0*p - 1.0) / std::sqrt(2.0*p*(1.0 - p));
        Real error = std::fabs(calculated - expected);
        Real tolerance = 1.0e-12 * std::max(1.0, std::fabs(expected));
        if (error > tolerance)
            BOOST_ERROR("Failed to reproduce inverse cumulative Student t "
                        "value for 2 degrees of freedom:"
                        << "\n    probability: " << p
                        << "\n    calculated:  " << calculated
                        << "\n    expected:    " << expected
                        << "\n    error:       " << error);
    }

    InverseCumulativeStudent inverse(4);
    if (inverse(0.0) != QL_MIN_REAL)
        BOOST_ERROR("Inverse cumulative Student t distribution at 0.0 "
                    "must return QL_MIN_REAL");
    if (inverse(1.0) != QL_MAX_REAL)
        BOOST_ERROR("Inverse cumulative Student t distribution at 1.0 "
                    "must return QL_MAX_REAL");
    BOOST_CHECK_EXCEPTION(inverse(-0.1), Error,
        ExpectedErrorMessage("undefined: must be 0 < x < 1"));
    BOOST_CHECK_EXCEPTION(inverse(1.1), Error,
        ExpectedErrorMessage("undefined: must be 0 < x < 1"));

    Integer ns[] = { 3, 4, 5, 10, 30, 100 };
    Real roundTripProbabilities[] = { 1.0e-10, 1.0e-8, 1.0e-6,
                                      1.0e-4, 0.001, 0.01, 0.10,
                                      0.25, 0.50, 0.75, 0.90, 0.99,
                                      0.999, 1.0 - 1.0e-4,
                                      1.0 - 1.0e-6, 1.0 - 1.0e-8,
                                      1.0 - 1.0e-10 };
    Real symmetryProbabilities[] = { 1.0e-8, 1.0e-6, 1.0e-4, 0.001,
                                     0.01, 0.10, 0.25 };

    for (Integer n : ns) {
        InverseCumulativeStudent inv(n);
        CumulativeStudentDistribution cdf(n);

        Real previous = QL_MIN_REAL;
        for (Real p : roundTripProbabilities) {
            Real x = inv(p);
            if (x <= previous)
                BOOST_ERROR("Inverse cumulative Student t distribution "
                            "is not increasing:"
                            << "\n    n:            " << n
                            << "\n    probability:  " << p
                            << "\n    value:        " << x
                            << "\n    previous:     " << previous);
            previous = x;

            Real calculated = cdf(x);
            Real error = std::fabs(calculated - p);
            Real tolerance = 1.0e-8;
            if (error > tolerance)
                BOOST_ERROR("Failed to reproduce Student t distribution "
                            "round-trip:"
                            << "\n    n:            " << n
                            << "\n    probability:  " << p
                            << "\n    inverse:      " << x
                            << "\n    calculated:   " << calculated
                            << "\n    error:        " << error);
        }

        for (Real p : symmetryProbabilities) {
            Real lower = inv(p);
            Real upper = inv(1.0 - p);
            Real error = std::fabs(lower + upper);
            Real tolerance = 1.0e-8 *
                std::max<Real>({1.0, std::fabs(lower), std::fabs(upper)});
            if (error > tolerance)
                BOOST_ERROR("Inverse cumulative Student t distribution "
                            "symmetry failure:"
                            << "\n    n:            " << n
                            << "\n    probability:  " << p
                            << "\n    lower:        " << lower
                            << "\n    upper:        " << upper
                            << "\n    error:        " << error);
        }
    }
}

BOOST_AUTO_TEST_CASE(testStudentDistribution) {
    BOOST_TEST_MESSAGE("Testing Student distribution...");
    StudentDistribution cauchy(1);
    QL_CHECK_CLOSE(cauchy(0.0), 1.0 / M_PI, 1.0e-10);
    QL_CHECK_CLOSE(cauchy(1.0), 0.5 / M_PI, 1.0e-10);

    StudentDistribution student(5);
    QL_CHECK_CLOSE(student(-1.0), student(1.0), 1.0e-12);

    CumulativeStudentDistribution cumulative(5);
    QL_CHECK_CLOSE(cumulative(0.0), 0.5, 1.0e-12);
    QL_CHECK_CLOSE(cumulative(-1.0), 1.0 - cumulative(1.0), 1.0e-12);

    BOOST_CHECK_EXCEPTION(StudentDistribution(0), Error,
                          ExpectedErrorMessage("invalid parameter for t-distribution"));
    BOOST_CHECK_EXCEPTION(CumulativeStudentDistribution(0), Error,
                          ExpectedErrorMessage("invalid parameter for t-distribution"));
}

BOOST_AUTO_TEST_CASE(testStudentDistributionLargeDegreesOfFreedom) {
    BOOST_TEST_MESSAGE("Testing Student distribution for large degrees of freedom...");

    // Reference values from the documented density formula, using mpmath at 60 digits.
    struct Datum {
        Integer n;
        Real x;
        Real expected;
    };
    const Datum data[] = {
        // controls below the old overflow threshold
        {1, 1.5, 0.097941503441166367},
        {5, 4.0, 0.0051237270519179142},
        {100, 0.0, 0.39794618693589379},
        {341, 0.0, 0.39864990833038344},
        // denominator overflow, gamma overflow, and larger degrees of freedom
        {341, 4.0, 0.000156792585295754},
        {342, 0.0, 0.39865076290462004},
        {343, 0.0, 0.39865161249775366},
        {400, 4.0, 0.00015326892192819562},
        {1000, 0.0, 0.39884255731385815},
        {1000, 1.5, 0.12950334867626564},
        {1000, 40.0, 8.0656771237521826e-209},
        {5000, 0.0, 0.39892233378621511},
        {100000, 0.0, 0.3989412830469784},
        {1000000, 1.5, 0.12951758149982351},
    };

    for (const auto& datum : data) {
        // Subtracting large log-gamma values loses accuracy as n grows.
        const Real tolerance = datum.n <= 5000 ? Real(1.0e-10) : Real(1.0e-7);
        const StudentDistribution density(datum.n);
        BOOST_TEST_CONTEXT("degrees of freedom: " << datum.n << ", x: " << datum.x) {
            QL_CHECK_CLOSE_FRACTION(density(datum.x), datum.expected, tolerance);
        }
    }

    // At the default Integer maximum, n + 1 must be evaluated in Real.
    const StudentDistribution largest(2147483647);
    QL_CHECK_CLOSE_FRACTION(largest(0.0), 0.39894228035498969, 1.0e-4);
}

BOOST_AUTO_TEST_CASE(testBivariateCumulativeStudent) {
    BOOST_TEST_MESSAGE(
        "Testing bivariate cumulative Student t distribution...");

    Real xs[14] = { 0.00,  0.50,  1.00,  1.50,  2.00,  2.50, 3.00, 4.00,  5.00,  6.00,  7.00,  8.00, 9.00, 10.00 };
    Natural ns[20] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 15, 20, 25, 30, 60, 90, 120, 150, 300, 600 };
    // Part of table 1 from the reference paper
    Real expected1[280] = {
        0.33333,  0.50000,  0.63497,  0.72338,  0.78063,  0.81943,  0.84704,  0.88332,  0.90590,  0.92124,  0.93231,  0.94066,  0.94719,  0.95243,
        0.33333,  0.52017,  0.68114,  0.78925,  0.85607,  0.89754,  0.92417,  0.95433,  0.96978,  0.97862,  0.98411,  0.98774,  0.99026,  0.99208,
        0.33333,  0.52818,  0.70018,  0.81702,  0.88720,  0.92812,  0.95238,  0.97667,  0.98712,  0.99222,  0.99497,  0.99657,  0.99756,  0.99821,
        0.33333,  0.53245,  0.71052,  0.83231,  0.90402,  0.94394,  0.96612,  0.98616,  0.99353,  0.99664,  0.99810,  0.99885,  0.99927,  0.99951,
        0.33333,  0.53510,  0.71701,  0.84196,  0.91449,  0.95344,  0.97397,  0.99095,  0.99637,  0.99836,  0.99918,  0.99956,  0.99975,  0.99985,
        0.33333,  0.53689,  0.72146,  0.84862,  0.92163,  0.95972,  0.97893,  0.99365,  0.99779,  0.99913,  0.99962,  0.99982,  0.99990,  0.99995,
        0.33333,  0.53819,  0.72470,  0.85348,  0.92679,  0.96415,  0.98230,  0.99531,  0.99857,  0.99950,  0.99981,  0.99992,  0.99996,  0.99998,
        0.33333,  0.53917,  0.72716,  0.85719,  0.93070,  0.96743,  0.98470,  0.99639,  0.99903,  0.99970,  0.99990,  0.99996,  0.99998,  0.99999,
        0.33333,  0.53994,  0.72909,  0.86011,  0.93375,  0.96995,  0.98650,  0.99713,  0.99931,  0.99981,  0.99994,  0.99998,  0.99999,  1.00000,
        0.33333,  0.54056,  0.73065,  0.86247,  0.93621,  0.97194,  0.98788,  0.99766,  0.99950,  0.99988,  0.99996,  0.99999,  1.00000,  1.00000,
        0.33333,  0.54243,  0.73540,  0.86968,  0.94362,  0.97774,  0.99168,  0.99890,  0.99985,  0.99998,  1.00000,  1.00000,  1.00000,  1.00000,
        0.33333,  0.54338,  0.73781,  0.87336,  0.94735,  0.98053,  0.99337,  0.99932,  0.99993,  0.99999,  1.00000,  1.00000,  1.00000,  1.00000,
        0.33333,  0.54395,  0.73927,  0.87560,  0.94959,  0.98216,  0.99430,  0.99952,  0.99996,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.33333,  0.54433,  0.74025,  0.87709,  0.95108,  0.98322,  0.99489,  0.99963,  0.99998,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.33333,  0.54528,  0.74271,  0.88087,  0.95482,  0.98580,  0.99623,  0.99983,  0.99999,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.33333,  0.54560,  0.74354,  0.88215,  0.95607,  0.98663,  0.99664,  0.99987,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.33333,  0.54576,  0.74396,  0.88279,  0.95669,  0.98704,  0.99683,  0.99989,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.33333,  0.54586,  0.74420,  0.88317,  0.95706,  0.98729,  0.99695,  0.99990,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.33333,  0.54605,  0.74470,  0.88394,  0.95781,  0.98777,  0.99717,  0.99992,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.33333,  0.54615,  0.74495,  0.88432,  0.95818,  0.98801,  0.99728,  0.99993,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000
    };
    // Part of table 2 from the reference paper
    Real expected2[280] = {
        0.16667,  0.36554,  0.54022,  0.65333,  0.72582,  0.77465,  0.80928,  0.85466,  0.88284,  0.90196,  0.91575,  0.92616,  0.93429,  0.94081,
        0.16667,  0.38889,  0.59968,  0.73892,  0.82320,  0.87479,  0.90763,  0.94458,  0.96339,  0.97412,  0.98078,  0.98518,  0.98823,  0.99044,
        0.16667,  0.39817,  0.62478,  0.77566,  0.86365,  0.91391,  0.94330,  0.97241,  0.98483,  0.99086,  0.99410,  0.99598,  0.99714,  0.99790,
        0.16667,  0.40313,  0.63863,  0.79605,  0.88547,  0.93396,  0.96043,  0.98400,  0.99256,  0.99614,  0.99782,  0.99868,  0.99916,  0.99944,
        0.16667,  0.40620,  0.64740,  0.80900,  0.89902,  0.94588,  0.97007,  0.98972,  0.99591,  0.99816,  0.99909,  0.99951,  0.99972,  0.99983,
        0.16667,  0.40829,  0.65345,  0.81794,  0.90820,  0.95368,  0.97607,  0.99290,  0.99755,  0.99904,  0.99958,  0.99980,  0.99989,  0.99994,
        0.16667,  0.40980,  0.65788,  0.82449,  0.91482,  0.95914,  0.98010,  0.99482,  0.99844,  0.99946,  0.99979,  0.99991,  0.99996,  0.99998,
        0.16667,  0.41095,  0.66126,  0.82948,  0.91981,  0.96314,  0.98295,  0.99605,  0.99895,  0.99968,  0.99989,  0.99996,  0.99998,  0.99999,
        0.16667,  0.41185,  0.66393,  0.83342,  0.92369,  0.96619,  0.98506,  0.99689,  0.99926,  0.99980,  0.99994,  0.99998,  0.99999,  1.00000,
        0.16667,  0.41257,  0.66608,  0.83661,  0.92681,  0.96859,  0.98667,  0.99748,  0.99946,  0.99987,  0.99996,  0.99999,  1.00000,  1.00000,
        0.16667,  0.41476,  0.67268,  0.84633,  0.93614,  0.97550,  0.99103,  0.99884,  0.99984,  0.99998,  1.00000,  1.00000,  1.00000,  1.00000,
        0.16667,  0.41586,  0.67605,  0.85129,  0.94078,  0.97877,  0.99292,  0.99930,  0.99993,  0.99999,  1.00000,  1.00000,  1.00000,  1.00000,
        0.16667,  0.41653,  0.67810,  0.85430,  0.94356,  0.98066,  0.99396,  0.99950,  0.99996,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.16667,  0.41698,  0.67947,  0.85632,  0.94540,  0.98189,  0.99461,  0.99962,  0.99998,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.16667,  0.41810,  0.68294,  0.86141,  0.94998,  0.98483,  0.99607,  0.99982,  0.99999,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.16667,  0.41847,  0.68411,  0.86312,  0.95149,  0.98577,  0.99651,  0.99987,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.16667,  0.41866,  0.68470,  0.86398,  0.95225,  0.98623,  0.99672,  0.99989,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.16667,  0.41877,  0.68505,  0.86449,  0.95270,  0.98650,  0.99684,  0.99990,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.16667,  0.41900,  0.68576,  0.86552,  0.95360,  0.98705,  0.99707,  0.99992,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,
        0.16667,  0.41911,  0.68612,  0.86604,  0.95405,  0.98731,  0.99719,  0.99993,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000,  1.00000
    };

    Real tolerance = 1.0e-5;
    for (Size i=0; i < std::size(ns); ++i) {
		BivariateCumulativeStudentDistribution f1(ns[i],  0.5);
		BivariateCumulativeStudentDistribution f2(ns[i], -0.5);
        for (Size j=0; j < std::size(xs); ++j) {
			Real calculated1 = f1(xs[j], xs[j]);
            Real reference1 = expected1[i*std::size(xs)+j];
			Real calculated2 = f2(xs[j], xs[j]);
            Real reference2 = expected2[i*std::size(xs)+j];
            if (std::fabs(calculated1 - reference1) > tolerance)
                BOOST_ERROR("Failed to reproduce CDF value at " << xs[j] <<
                            "\n    calculated: " << calculated1 <<
                            "\n    expected:   " << reference1);
            if (std::fabs(calculated2 - reference2) > tolerance)
                BOOST_ERROR("Failed to reproduce CDF value at " << xs[j] <<
                            "\n    calculated: " << calculated2 <<
                            "\n    expected:   " << reference1);
		}
	}

    // a few more random cases
    BivariateStudentTestData cases[] = {
        {2,    -1.0,   5.0,   8.0,   0.973491},
        {2,     1.0,  -2.0,   8.0,   0.091752},
        {2,     1.0,   5.25, -9.5,   0.005450},
        {3,    -0.5,  -5.0,  -5.0,   0.000220},
        {4,    -1.0,  -8.0,   7.5,   0.0},
        {4,     0.5,  -5.5,  10.0,   0.002655},
        {4,     1.0,  -5.0,   6.0,   0.003745},
        {4,     1.0,   6.0,   5.5,   0.997336},
        {5,    -0.5,  -7.0,  -6.25,  0.000004},
        {5,    -0.5,   3.75, -7.25,  0.000166},
        {5,    -0.5,   7.75, -1.25,  0.133073},
        {6,     0.0,   7.5,   3.25,  0.991149},
        {7,    -0.5,  -1.0,  -8.5,   0.000001},
        {7,    -1.0,  -4.25, -4.0,   0.0},
        {7,     0.0,   0.5,  -2.25,  0.018819},
        {8,    -1.0,   8.25,  1.75,  0.940866},
        {8,     0.0,   2.25,  4.75,  0.972105},
        {9,    -0.5,  -4.0,   8.25,  0.001550},
        {9,    -1.0,  -1.25, -8.75,  0.0},
        {9,    -1.0,   5.75, -6.0,   0.0},
        {9,     0.5,  -6.5,  -9.5,   0.000001},
        {9,     1.0,  -2.0,   9.25,  0.038276},
        {10,   -1.0,  -0.5,   6.0,   0.313881},
        {10,    0.5,   0.0,   9.25,  0.5},
        {10,    0.5,   6.75, -2.25,  0.024090},
        {10,    1.0,  -1.75, -1.0,   0.055341},
        {15,    0.0,  -1.25, -4.75,  0.000029},
        {15,    0.0,  -2.0,  -1.5,   0.003411},
        {15,    0.5,   3.0,  -3.25,  0.002691},
        {20,   -0.5,   2.0,  -1.25,  0.098333},
        {20,   -1.0,   3.0,   8.0,   0.996462},
        {20,    0.0,  -7.5,   1.5,   0.0},
        {20,    0.5,   1.25,  9.75,  0.887136},
        {25,   -1.0,  -4.25,  5.0,   0.000111},
        {25,    0.5,   9.5,  -1.5,   0.073069},
        {25,    1.0,  -6.5,  -3.25,  0.0},
        {30,   -1.0,  -7.75, 10.0,   0.0},
        {30,    1.0,   0.5,   9.5,   0.689638},
        {60,   -1.0,  -3.5,  -8.25,  0.0},
        {60,   -1.0,   4.25,  0.75,  0.771869},
        {60,   -1.0,   5.75,  3.75,  0.9998},
        {60,    0.5,  -4.5,   8.25,  0.000016},
        {60,    1.0,   6.5,  -4.0,   0.000088},
        {90,   -0.5,  -3.75, -2.75,  0.0},
        {90,    0.5,   8.75, -7.0,   0.0},
        {120,   0.0,  -3.5,  -9.25,  0.0},
        {120,   0.0,  -8.25,  5.0,   0.0},
        {120,   1.0,  -0.75,  3.75,  0.227361},
        {120,   1.0,  -3.5,  -8.0,   0.0},
        {150,   0.0,  10.0,  -1.75,  0.041082},
        {300,  -0.5,  -6.0,   3.75,  0.0},
        {300,  -0.5,   3.5,  -4.5,   0.000004},
        {300,   0.0,   6.5,  -5.0,   0.0},
        {600,  -0.5,   9.25,  1.5,   0.93293},
        {600,  -1.0,  -9.25,  1.5,   0.0},
        {600,   0.5,  -5.0,   8.0,   0.0},
        {600,   1.0,  -2.75, -9.0,   0.0},
        {1000, -0.5,  -2.5,   0.25,  0.000589},
        {1000, -0.5,   3.0,   1.0,   0.839842},
        {2000, -1.0,   9.0,  -4.75,  0.000001},
        {2000,  0.5,   9.75,  7.25,  1.0},
        {2000,  1.0,   0.75, -9.0,   0.0},
        {5000, -0.5,   9.75,  5.5,   1.0},
        {5000, -1.0,   6.0,   1.0,   0.841321},
        {5000,  1.0,   4.0,  -7.75,  0.0},
        {10000, 0.5,   1.5,   6.0,   0.933177}
    };

    tolerance = 1.0e-6;
    for (auto& i : cases) {
        BivariateCumulativeStudentDistribution f(i.n, i.rho);
        Real calculated = f(i.x, i.y);
        Real expected = i.result;
        if (std::fabs(calculated - expected) > tolerance)
            BOOST_ERROR("Failed to reproduce CDF value:"
                        << "\n    n:   " << i.n << "\n    rho: " << i.rho << "\n    x:   " << i.x
                        << "\n    y:   " << i.y << "\n    calculated: " << calculated
                        << "\n    expected:   " << expected);
    }
}

BOOST_AUTO_TEST_CASE(testBivariateCumulativeStudentInvalidParameters) {
    BOOST_TEST_MESSAGE("Testing bivariate cumulative Student distribution with invalid parameters...");
    BOOST_CHECK_EXCEPTION(
        BivariateCumulativeStudentDistribution(0, 0.0), Error,
        ExpectedErrorMessage("degrees of freedom must be positive"));
    BOOST_CHECK_EXCEPTION(
        BivariateCumulativeStudentDistribution(1, -1.1), Error,
        ExpectedErrorMessage("rho must be in [-1, 1]"));
    BOOST_CHECK_EXCEPTION(
        BivariateCumulativeStudentDistribution(1, 1.1), Error,
        ExpectedErrorMessage("rho must be in [-1, 1]"));
    BOOST_CHECK_EXCEPTION(
        BivariateCumulativeStudentDistribution(1, std::numeric_limits<Real>::quiet_NaN()), Error,
        ExpectedErrorMessage("rho must be in [-1, 1]"));
    BOOST_CHECK_EXCEPTION(
        BivariateCumulativeStudentDistribution(1, std::numeric_limits<Real>::infinity()), Error,
        ExpectedErrorMessage("rho must be in [-1, 1]"));
    BOOST_CHECK_EXCEPTION(
        BivariateCumulativeStudentDistribution(1, -std::numeric_limits<Real>::infinity()), Error,
        ExpectedErrorMessage("rho must be in [-1, 1]"));
}

BOOST_AUTO_TEST_CASE(testBivariateCumulativeStudentBoundaryContinuity) {
    BOOST_TEST_MESSAGE("Testing bivariate cumulative Student distribution at the correlation boundaries...");
    Natural n = 5;
    CumulativeStudentDistribution univariate(n);
    BivariateCumulativeStudentDistribution perfectlyPositive(n, 1.0);
    BivariateCumulativeStudentDistribution perfectlyNegative(n, -1.0);
    BivariateCumulativeStudentDistribution symmetric(n, 0.5);
    Real points[] = {-2.0, -0.25, 0.0, 1.5};
    Real tolerance = 1.0e-10;

    for (Real x : points) {
        for (Real y : points) {
            Real positiveExpected = univariate(std::min(x, y));
            QL_CHECK_SMALL(perfectlyPositive(x, y) - positiveExpected, tolerance);

            Real negativeExpected = x < -y ? Real(0.0) : Real(univariate(x) - univariate(-y));
            QL_CHECK_SMALL(perfectlyNegative(x, y) - negativeExpected, tolerance);
        }
    }

    QL_CHECK_SMALL(symmetric(0.75, -1.25) - symmetric(-1.25, 0.75), tolerance);

    Real epsilon = 1.0e-7;
    QL_CHECK_SMALL(perfectlyPositive(1.0, 1.0 + epsilon) -
                         perfectlyPositive(1.0, 1.0 - epsilon),
                     1.0e-6);
    QL_CHECK_SMALL(perfectlyNegative(1.0, -1.0 + epsilon) -
                         perfectlyNegative(1.0, -1.0 + 2.0 * epsilon),
                     1.0e-6);
    QL_CHECK_SMALL(perfectlyNegative(1.0, -1.0 - epsilon) -
                         perfectlyNegative(1.0, -1.0 - 2.0 * epsilon),
                     1.0e-6);
}

BOOST_AUTO_TEST_CASE(testBivariateCumulativeStudentVsBivariate) {
    BOOST_TEST_MESSAGE(
        "Testing bivariate cumulative Student t distribution for large N...");

    Natural n = 10000;  // for this value, the distribution should be
                        // close to a bivariate normal distribution.

    for (Real rho = -1.0; rho < 1.01; rho += 0.25) {
        BivariateCumulativeStudentDistribution T(n, rho);
        BivariateCumulativeNormalDistribution N(rho);

        Real avgDiff = 0.0;
        Size m = 0;
        Real tolerance = 4.0e-5;
        for (Real x = -10; x < 10.1; x += 0.5) {
            for (Real y = -10; y < 10.1; y += 0.5) {
                Real calculated = T(x, y);
                Real expected = N(x, y);
                Real diff = std::fabs(calculated - expected);
                if (diff > tolerance)
                    BOOST_ERROR("Failed to reproduce limit value:" <<
                                "\n    rho: " << rho <<
                                "\n    x:   " << x <<
                                "\n    y:   " << y <<
                                "\n    calculated: " << calculated <<
                                "\n    expected:   " << expected);
                
                avgDiff += diff;
                ++m;
            }
        }
        avgDiff /= m;
        if (avgDiff > 3.0e-6)
            BOOST_ERROR("Failed to reproduce average limit value:" <<
                        "\n    rho: " << rho <<
                        "\n    average error: " << avgDiff);
    }
}

BOOST_AUTO_TEST_CASE(testInvCDFviaStochasticCollocation) {
    BOOST_TEST_MESSAGE(
        "Testing inverse CDF based on stochastic collocation...");

    const Real k = 3.0;
    const Real lambda = 1.0;

    const InverseCumulativeNormal invNormalCDF;
    const CumulativeNormalDistribution normalCDF;
    const InverseNonCentralChiSquared invCDF(k, lambda);

    const StochasticCollocationInvCDF scInvCDF10(invCDF, 10);

    // low precision
    for (Real x=-3.0; x < 3.0; x+=0.1) {
        const Real u = normalCDF(x);

        const Real calculated1 = scInvCDF10(u);
        const Real calculated2 = scInvCDF10.value(x);
        const Real expected = invCDF(u);

        if (std::fabs(calculated1 - calculated2) > 1e-6) {
            BOOST_FAIL("Failed to reproduce equal stochastic collocation "
                       "inverse CDF" <<
                       "\n    x: " << x <<
                       "\n    calculated via normal distribution : "
                           << calculated2 <<
                       "\n    calculated via uniform distribution: "
                           << calculated1 <<
                       "\n    diff: " << calculated1 - calculated2);
        }

        const Real tol = 1e-2;
        if (std::fabs(calculated2 - expected) > tol) {
            BOOST_FAIL("Failed to reproduce invCDF with "
                       "stochastic collocation method" <<
                       "\n    x: " << x <<
                       "\n    invCDF  :" << expected <<
                       "\n    scInvCDF: " << calculated2 <<
                       "\n    diff    : " << std::fabs(expected-calculated2) <<
                       "\n    tol     : " << tol);
        }
    }

    // high precision
    const StochasticCollocationInvCDF scInvCDF30(invCDF, 30, 0.9999999);
    for (Real x=-4.0; x < 4.0; x+=0.1) {
        const Real u = normalCDF(x);

        const Real expected = invCDF(u);
        const Real calculated = scInvCDF30(u);

        const Real tol = 1e-6;
        if (std::fabs(calculated - expected) > tol) {
            BOOST_FAIL("Failed to reproduce invCDF with "
                       "stochastic collocation method" <<
                       "\n    x: " << x <<
                       "\n    invCDF  :" << expected <<
                       "\n    scInvCDF: " << calculated <<
                       "\n    diff    : " << std::fabs(expected-calculated) <<
                       "\n    tol     : " << tol);
        }
    }
}

BOOST_AUTO_TEST_CASE(testSankaranApproximation) {
    BOOST_TEST_MESSAGE("Testing Sankaran approximation for the "
                       "non-central cumulative chi-square distribution...");

    const Real dfs[] = {2,2,2,4,4};
    const Real ncps[] = {1,2,3,1,2,3};

    const Real tol = 0.01;
    for (Real df : dfs) {
        for (Real ncp : ncps) {
            const NonCentralCumulativeChiSquareDistribution d(df, ncp);
            const NonCentralCumulativeChiSquareSankaranApprox sankaran(df, ncp);

            for (Real x=0.25; x < 10; x+=0.1) {
                const Real expected = d(x);
                const Real calculated = sankaran(x);
                const Real diff = std::fabs(expected - calculated);

                if (diff > tol) {
                    BOOST_ERROR("Failed to match accuracy of Sankaran approximation"""
                           "\n    df        : " << df <<
                           "\n    ncp       : " << ncp <<
                           "\n    x         : " << x <<
                           "\n    expected  : " << expected <<
                           "\n    calculated: " << calculated <<
                           "\n    diff      : " << diff <<
                           "\n    tol       : " << tol);
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testCumulativeNormalTail) {

    BOOST_TEST_MESSAGE("Testing error function and cumulative normal in the upper tail...");

    // erf(x) rounds to 1 for x >= 6 (erfc(6) is about 2e-17), so the
    // implementation has to saturate to exactly 1 there.  If it stops
    // short of 1, the cumulative normal built on it is no longer
    // monotonic and deep in-the-money option prices fall below their
    // intrinsic value.
    ErrorFunction erf;
    for (Real x : {6.0, 6.5, 7.0, 10.0, 28.0, 100.0}) {
        Real y = erf(x);
        if (y != 1.0)
            BOOST_ERROR("erf(" << x << ") is below 1 by " << 1.0 - y);
        y = erf(-x);
        if (y != -1.0)
            BOOST_ERROR("erf(" << -x << ") is above -1 by " << y + 1.0);
    }

    // erf must not decrease when crossing the saturation threshold
    Real previous = erf(5.5);
    for (Size i = 1; i <= 1000; ++i) {
        Real x = 5.5 + i * 0.001;
        Real y = erf(x);
        if (y < previous || y > 1.0)
            BOOST_ERROR("erf is not monotonic at x = " << x
                        << ": decreased by " << previous - y);
        previous = y;
    }

    CumulativeNormalDistribution cum;
    for (Real z : {8.5, 9.0, 10.0, 20.0, 40.0}) {
        Real p = cum(z);
        if (p != 1.0)
            BOOST_ERROR("N(" << z << ") is below 1 by " << 1.0 - p);
    }

    previous = cum(7.0);
    for (Size i = 1; i <= 3000; ++i) {
        Real z = 7.0 + i * 0.001;
        Real p = cum(z);
        if (p < previous || p > 1.0)
            BOOST_ERROR("cumulative normal is not monotonic at z = " << z
                        << ": decreased by " << previous - p);
        previous = p;
    }

}

BOOST_AUTO_TEST_CASE(testCumulativeChiSquareDistribution) {
    BOOST_TEST_MESSAGE("Testing cumulative chi-square distribution...");
    CumulativeChiSquareDistribution chiSquare(2.0);
    BOOST_CHECK_EQUAL(chiSquare(-1.0), 0.0);
    BOOST_CHECK_EQUAL(chiSquare(0.0), 0.0);
    QL_CHECK_CLOSE(chiSquare(2.0), 1.0 - std::exp(-1.0), 1.0e-5);

    NonCentralCumulativeChiSquareDistribution nonCentral(4.0, 1.0);
    BOOST_CHECK_EQUAL(nonCentral(0.0), 0.0);
    BOOST_CHECK_EQUAL(nonCentral(-1.0), 0.0);
}

BOOST_AUTO_TEST_CASE(testCumulativeChiSquareDistributionLargeDegreesOfFreedom) {
    BOOST_TEST_MESSAGE("Testing cumulative chi-square distribution "
                       "for large degrees of freedom...");

    // degrees of freedom, x and the cumulative distribution, calculated with mpmath 1.3.0
    // at 60 digits
    const Real data[][3] = {// moderate degrees of freedom
                            {4.0, 3.0, 0.44217459962892543},
                            {100.0, 100.0, 0.51880831547204328},
                            // large degrees of freedom, around and below x = df
                            {794.0, 794.0, 0.50667420590589164},
                            {1000.0, 960.0, 0.1862819731903246},
                            {1000.0, 1000.0, 0.50594714617076036},
                            {2000.0, 2000.0, 0.50420524418021551},
                            {10000.0, 10000.0, 0.50188063403381736}};

    for (const auto& row : data) {
        BOOST_TEST_CONTEXT("degrees of freedom " << row[0] << ", x " << row[1]) {
            CumulativeChiSquareDistribution chiSquare(row[0]);
            Real calculated = Null<Real>();
            BOOST_CHECK_NO_THROW(calculated = chiSquare(row[1]));
            if (calculated != Null<Real>())
                QL_CHECK_CLOSE_FRACTION(calculated, row[2], 1.0e-12);
        }
    }
}

BOOST_AUTO_TEST_CASE(testNonCentralChiSquareLargeArguments) {
    BOOST_TEST_MESSAGE("Testing the non-central cumulative chi-square distribution "
                       "for large non-centrality and large arguments...");

    // for ncp/2 or x/2 above about 708, exp(-ncp/2) or the first
    // term of the series underflow; the distribution used to return
    // 0 instead of the actual value (up to 1).
    const Real dfs[] = {0.5, 1.0, 4.8, 20.0};
    const Real ncps[] = {0.0, 1.0, 10.0, 1400.0, 1600.0, 5000.0, 20000.0};
    const Real ks[] = {-8.0, -3.0, -1.0, 0.0, 1.0, 3.0, 8.0, 50.0};

    const Real tol = 1e-10;
    for (Real df : dfs) {
        for (Real ncp : ncps) {
            const NonCentralCumulativeChiSquareDistribution d(df, ncp);
            const boost::math::non_central_chi_squared_distribution<Real> ref(df, ncp);

            const Real mean = df + ncp;
            const Real stdDev = std::sqrt(2.0*(df + 2.0*ncp));
            std::vector<Real> xs = {1500.0, 2000.0, 1.0e4, 1.0e6, 1.0e12};
            for (Real k : ks) {
                if (mean + k*stdDev > 0.0)
                    xs.push_back(mean + k*stdDev);
            }

            for (Real x : xs) {
                const Real expected = boost::math::cdf(ref, x);
                const Real calculated = d(x);
                const Real diff = std::fabs(expected - calculated);

                if (diff > tol) {
                    BOOST_ERROR("Failed to reproduce non-central chi-square cdf"
                                "\n    df        : " << df <<
                                "\n    ncp       : " << ncp <<
                                "\n    x         : " << x <<
                                "\n    expected  : " << expected <<
                                "\n    calculated: " << calculated <<
                                "\n    diff      : " << diff <<
                                "\n    tol       : " << tol);
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testInverseNonCentralChiSquareDefaultEvaluations) {
    BOOST_TEST_MESSAGE("Testing the inverse non-central cumulative chi-square "
                       "distribution with its default arguments...");

    // the bracketing and the Brent solver share the evaluation budget;
    // with the former default of 10 evaluations, more than half of these
    // cases threw instead of returning the quantile.
    const Real dfs[] = {0.5, 2.0, 8.2, 14.7, 30.0};
    const Real ncps[] = {0.5, 6.1, 24.8, 40.0};
    const Real ps[] = {0.02, 0.1, 0.5, 0.9, 0.98};

    for (Real df : dfs) {
        for (Real ncp : ncps) {
            const InverseNonCentralCumulativeChiSquareDistribution inv(df, ncp);
            const InverseNonCentralChiSquared ref(df, ncp);
            for (Real p : ps) {
                BOOST_TEST_CONTEXT("df " << df << ", ncp " << ncp << ", p " << p) {
                    Real calculated = Null<Real>();
                    BOOST_CHECK_NO_THROW(calculated = inv(p));
                    if (calculated != Null<Real>()) {
                        const Real expected = ref(p);
                        QL_CHECK_SMALL(Real((calculated - expected) /
                                            std::max<Real>(1.0, expected)),
                                       1.0e-7);
                    }
                }
            }
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
