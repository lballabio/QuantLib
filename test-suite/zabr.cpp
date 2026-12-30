/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2014 Peter Caspers
 Copyright (C) 2026 Aaditya Panikath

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
#include <ql/termstructures/volatility/sabrsmilesection.hpp>
#include <ql/termstructures/volatility/zabrsmilesection.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(ZabrTests)

BOOST_AUTO_TEST_CASE(testLocalVolatilityAtShortExpiries) {
    BOOST_TEST_MESSAGE("Testing ZABR local volatility at short expiries...");

    const Rate forward = 0.05;
    // With little volatility of volatility, the short-maturity formula is nearly exact.
    const std::vector<Real> params = {0.02, 0.5, 0.01, 0.0, 1.0};
    for (Time expiry : {1.0 / 52, 1.0 / 12, 0.25, 1.0}) {
        const ZabrSmileSection<ZabrLocalVolatility> smile(expiry, forward, params);
        const ZabrSmileSection<ZabrShortMaturityNormal> reference(expiry, forward, params);
        const Real stdDev = params[0] * std::pow(forward, params[1]) * std::sqrt(expiry);
        for (Integer i = -8; i <= 8; ++i) {
            const Rate strike = forward + i * stdDev / 4;
            BOOST_TEST_CONTEXT("expiry = " << expiry << ", strike = " << strike) {
                QL_CHECK_CLOSE(smile.volatility(strike), reference.volatility(strike), 0.2);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testLocalVolatilityZeroTail) {
    BOOST_TEST_MESSAGE("Testing ZABR call extrapolation when the last call is worthless...");

    const ZabrSmileSection<ZabrLocalVolatility> smile(1.0 / 12, 0.05, {0.02, 0.5, 0.01, 0.0, 1.0});
    Real previous = QL_MAX_REAL;
    for (Rate strike : {1.0, 1.0001, 1.05, 2.0, 50.0}) {
        const Real price = smile.optionPrice(strike);
        BOOST_TEST_CONTEXT("strike = " << strike) {
            BOOST_CHECK(std::isfinite(value(price)));
            BOOST_CHECK_GE(price, 0.0);
            BOOST_CHECK_LE(price, previous);
        }
        previous = price;
    }
}

BOOST_AUTO_TEST_CASE(testLocalVolatilityPositiveTail) {
    BOOST_TEST_MESSAGE("Testing ZABR call extrapolation when the last call has value...");

    const ZabrSmileSection<ZabrLocalVolatility> smile(30.0, 0.05, {0.08, 0.7, 0.4, -0.3, 1.0});
    Real previous = smile.optionPrice(1.0);
    for (Rate strike : {1.0001, 1.5, 5.0}) {
        const Real price = smile.optionPrice(strike);
        BOOST_CHECK_GT(price, 0.0);
        BOOST_CHECK_LT(price, previous);
        if (strike == 1.0001)
            QL_CHECK_SMALL(previous - price, 1e-5);
        previous = price;
    }
}

BOOST_AUTO_TEST_CASE(testLocalVolatilityNearZeroStrike) {
    BOOST_TEST_MESSAGE("Testing ZABR local volatility call prices near zero strike...");

    // The sixth half-standard-deviation step below the forward can round to just above zero.
    const Rate forward = 0.03;
    const Time expiry = 0.25;
    const Real alpha = 2.0 / 3, beta = 1.0, nu = 0.4, rho = 0.0, gamma = 1.0;
    const ZabrSmileSection<ZabrLocalVolatility> smile(
        expiry, forward, {alpha, beta, nu, rho, gamma}, {0.25, 0.5, 0.75, 1, 1.25, 1.5, 2, 3});
    const ZabrModel model(expiry, forward, alpha, beta, nu, rho, gamma);

    for (Integer i = 1; i < 100; ++i) {
        const Rate strike = forward * i / 100;
        const Real expected = model.fdPrice(std::vector<Real>{strike, 20 * forward}).front();
        BOOST_TEST_CONTEXT("strike = " << strike) {
            QL_CHECK_SMALL(smile.optionPrice(strike) - expected, 1e-5 * forward);
        }
    }
}

BOOST_AUTO_TEST_CASE(testConsistency) {
    BOOST_TEST_MESSAGE("Testing the consistency of ZABR interpolation...");

    Real tol = 1E-4;

    Real alpha = 0.08;
    Real beta = 0.70;
    Real nu = 0.20;
    Real rho = -0.30;
    Real tau = 5.0;
    Real forward = 0.03;

    SabrSmileSection sabr(tau, forward,
                          {alpha, beta, nu, rho});

    ZabrSmileSection<ZabrShortMaturityLognormal> zabr0(tau, forward,
                                                       {alpha, beta, nu, rho, 1.0});

    ZabrSmileSection<ZabrShortMaturityNormal> zabr1(tau, forward,
                                                    {alpha, beta, nu, rho, 1.0});

    ZabrSmileSection<ZabrLocalVolatility> zabr2(tau, forward,
                                                {alpha, beta, nu, rho, 1.0});

    // for full finite prices reduce the number of intermediate points here
    // below the recommended value to speed up the test
    ZabrSmileSection<ZabrFullFd> zabr3(tau, forward,
                                       {alpha, beta, nu, rho, 1.0},
                                       std::vector<Real>(), 2);

    Real k = 0.0001;
    while (k <= 0.70) {
        Real c0 = sabr.optionPrice(k);
        Real z0 = zabr0.optionPrice(k);
        Real z1 = zabr1.optionPrice(k);
        Real z2 = zabr2.optionPrice(k);
        Real z3 = zabr3.optionPrice(k);
        if (std::fabs(z0 - c0) > tol)
            BOOST_ERROR("Zabr short maturity lognormal expansion price "
                          "("
                          << z0 << ") deviates from Sabr Hagan 2002 price "
                                   "by " << (z0 - c0));
        if (std::fabs(z1 - c0) > tol)
            BOOST_ERROR("Zabr short maturity normal expansion price "
                          "("
                          << z1 << ") deviates from Sabr Hagan 2002 price "
                                   "by " << (z1 - c0));
        if (std::fabs(z2 - c0) > tol)
            BOOST_ERROR("Zabr local volatility price "
                          "("
                          << z2 << ") deviates from Sabr Hagan 2002 price "
                                   "by " << (z2 - c0));
        if (std::fabs(z3 - c0) > tol)
            BOOST_ERROR("Zabr full finite difference price "
                          "("
                          << z3 << ") deviates from Sabr Hagan 2002 price "
                                   "by " << (z3 - c0));
        k += 0.0001;
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
