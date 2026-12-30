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
#include <ql/math/interpolations/zabrinterpolation.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/termstructures/volatility/sabrsmilesection.hpp>
#include <ql/termstructures/volatility/zabrsmilesection.hpp>
#include <numeric>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(ZabrTests)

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

template <class Kernel>
void checkZabrPrices(const std::vector<Rate>& strikes,
                     const std::vector<Real>& moneyness = {},
                     Size fdRefinement = 5) {
    const Time t = 5.0;
    const Rate forward = 0.03;
    const std::vector<Real> params = {0.045, 0.5, 0.4, -0.2, 1.0};
    ZabrSmileSection<Kernel> lognormal(t, forward, params, moneyness, fdRefinement);
    ZabrSmileSection<Kernel> normal(t, forward, params, moneyness, fdRefinement, Normal);
    BOOST_CHECK_EQUAL(lognormal.volatilityType(), ShiftedLognormal);
    BOOST_CHECK_EQUAL(normal.volatilityType(), Normal);
    for (Rate strike : strikes) {
        const Real expected = lognormal.optionPrice(strike);
        const Real price = bachelierBlackFormula(Option::Call, strike, forward,
                                                 normal.volatility(strike) * std::sqrt(t));
        QL_CHECK_SMALL(normal.optionPrice(strike) - expected, 1e-8);
        QL_CHECK_SMALL(price - expected, 1e-8);
    }
}

BOOST_AUTO_TEST_CASE(testZabrNormalPrices) {
    BOOST_TEST_MESSAGE("Testing ZABR prices under both volatility conventions...");
    const std::vector<Rate> strikes = {0.005, 0.015, 0.03, 0.05, 0.10};
    checkZabrPrices<ZabrShortMaturityLognormal>(strikes);
    checkZabrPrices<ZabrShortMaturityNormal>(strikes);
    checkZabrPrices<ZabrLocalVolatility>(strikes);
    // Keep the full finite-difference grid small to limit the cost of the test.
    checkZabrPrices<ZabrFullFd>({0.02, 0.03, 0.04}, {0.5, 0.75, 1.0, 1.5, 2.0}, 1);
}

template <class Kernel>
void checkZabrMinStrike() {
    const Time t = 5.0;
    const Rate forward = 0.03;
    const std::vector<Real> params = {0.045, 0.5, 0.4, -0.2, 1.0};
    const ZabrSmileSection<Kernel> lognormal(t, forward, params);
    const ZabrSmileSection<Kernel> normal(t, forward, params, {}, 5, Normal);
    BOOST_CHECK_EQUAL(lognormal.minStrike(), 0.0);
    BOOST_CHECK_LE(normal.minStrike(), -1.0);
}

BOOST_AUTO_TEST_CASE(testZabrMinStrike) {
    BOOST_TEST_MESSAGE("Testing minimum strikes for lognormal and normal ZABR smiles...");
    checkZabrMinStrike<ZabrShortMaturityLognormal>();
    checkZabrMinStrike<ZabrShortMaturityNormal>();
    checkZabrMinStrike<ZabrLocalVolatility>();
}

template <class Kernel>
void checkZabrNonPositiveStrikes(Real alpha, Real beta) {
    const Date today = Settings::instance().evaluationDate();
    const Rate forward = 0.03;
    ZabrSmileSection<Kernel> section(today + 5 * Years, forward, {alpha, beta, 0.4, -0.2, 1.0},
                                     Actual365Fixed(), {}, 5, Normal);
    BOOST_CHECK_EQUAL(section.volatilityType(), Normal);
    for (Rate strike : {0.0, -0.02}) {
        const Volatility vol = section.volatility(strike);
        const Real call = section.optionPrice(strike, Option::Call);
        const Real put = section.optionPrice(strike, Option::Put);
        BOOST_CHECK(std::isfinite(value(vol)));
        BOOST_CHECK(std::isfinite(value(call)));
        BOOST_CHECK(std::isfinite(value(put)));
        BOOST_CHECK_GE(vol, 0.0);
        BOOST_CHECK_GE(put, 0.0);
        QL_CHECK_SMALL(call - put - (forward - strike), 1e-10);
    }
}

BOOST_AUTO_TEST_CASE(testZabrNormalNonPositiveStrikes) {
    BOOST_TEST_MESSAGE("Testing normal ZABR smiles at zero and negative strikes...");
    checkZabrNonPositiveStrikes<ZabrShortMaturityLognormal>(0.045, 0.5);
    checkZabrNonPositiveStrikes<ZabrShortMaturityNormal>(0.045, 0.5);
    checkZabrNonPositiveStrikes<ZabrLocalVolatility>(0.045, 0.5);
    checkZabrNonPositiveStrikes<ZabrShortMaturityLognormal>(0.25, 1.0);
    checkZabrNonPositiveStrikes<ZabrShortMaturityNormal>(0.25, 1.0);
    checkZabrNonPositiveStrikes<ZabrLocalVolatility>(0.25, 1.0);
}

BOOST_AUTO_TEST_CASE(testZabrVegaWeights) {
    BOOST_TEST_MESSAGE("Testing ZABR interpolation weights for normal and lognormal quotes...");
    const Time t = 5.0;
    const Rate forward = 0.03;
    const std::vector<Rate> strikes = {0.02, 0.025, 0.03, 0.035, 0.04};
    const std::vector<Volatility> normalVols = {0.0085, 0.0082, 0.0080, 0.0081, 0.0083};
    const std::vector<Volatility> blackVols = {0.32, 0.29, 0.27, 0.25, 0.24};
    using Interpolation = ZabrInterpolation<ZabrShortMaturityLognormal>;
    // Fix all parameters to isolate the weights from the optimization.
    Interpolation normal(strikes.begin(), strikes.end(), normalVols.begin(), t, forward,
                         0.045, 0.5, 0.4, -0.2, 1.0, true, true, true, true, true, true,
                         {}, {}, 0.002, false, 50, Normal);
    Interpolation lognormal(strikes.begin(), strikes.end(), blackVols.begin(), t, forward,
                            0.045, 0.5, 0.4, -0.2, 1.0, true, true, true, true, true, true);
    normal.update();
    lognormal.update();
    std::vector<Real> normalVegas, blackVegas;
    for (Size i = 0; i < strikes.size(); ++i) {
        normalVegas.push_back(bachelierBlackFormulaStdDevDerivative(
            strikes[i], forward, normalVols[i] * std::sqrt(t)));
        blackVegas.push_back(blackFormulaStdDevDerivative(
            strikes[i], forward, blackVols[i] * std::sqrt(t)));
    }
    const Real normalSum = std::accumulate(normalVegas.begin(), normalVegas.end(), Real(0.0));
    const Real blackSum = std::accumulate(blackVegas.begin(), blackVegas.end(), Real(0.0));
    for (Size i = 0; i < strikes.size(); ++i) {
        QL_CHECK_SMALL(normal.interpolationWeights()[i] - normalVegas[i] / normalSum, 1e-12);
        BOOST_CHECK_LE(normal.interpolationWeights()[i], 0.25);
        QL_CHECK_SMALL(lognormal.interpolationWeights()[i] - blackVegas[i] / blackSum, 1e-12);
    }
}

template <class Specs>
std::vector<Real> zabrWeights(const std::vector<Volatility>& vols,
                              VolatilityType volatilityType,
                              const std::vector<Real>& addParams) {
    const Rate forward = 0.03;
    const std::vector<Rate> strikes = {0.02, 0.025, 0.03, 0.035, 0.04};
    using Iterator = std::vector<Real>::const_iterator;
    QuantLib::detail::XABRInterpolationImpl<Iterator, Iterator, Specs> fit(
        strikes.begin(), strikes.end(), vols.begin(), 5.0, forward,
        {0.045, 0.5, 0.4, -0.2, 1.0}, {true, true, true, true, true}, true,
        {}, {}, 0.002, false, 50, addParams, volatilityType);
    fit.update();
    return fit.weights_;
}

BOOST_AUTO_TEST_CASE(testZabrIgnoresAdditionalParameters) {
    BOOST_TEST_MESSAGE("Testing that additional parameters do not change ZABR weights...");

    using Specs = QuantLib::detail::ZabrSpecs<ZabrShortMaturityLognormal>;
    const std::vector<Volatility> vols = {0.29, 0.28, 0.27, 0.26, 0.25};
    const auto reference = zabrWeights<Specs>(vols, ShiftedLognormal, {});
    const auto weights = zabrWeights<Specs>(vols, ShiftedLognormal, {1.0});
    BOOST_REQUIRE_EQUAL(reference.size(), vols.size());
    BOOST_REQUIRE_EQUAL(weights.size(), vols.size());
    for (Size i = 0; i < vols.size(); ++i)
        QL_CHECK_CLOSE_FRACTION(weights[i], reference[i], 1e-12);
}

BOOST_AUTO_TEST_CASE(testZabrCustomVegaWeights) {
    BOOST_TEST_MESSAGE("Testing custom four-argument ZABR weights with normal quotes...");

    struct EqualWeights : QuantLib::detail::ZabrSpecs<ZabrShortMaturityLognormal> {
        using ZabrSpecs::weight;
        Real weight(Real, Real, Real, const std::vector<Real>&) { return 1.0; }
    };

    const std::vector<Volatility> vols = {0.0085, 0.0082, 0.0080, 0.0081, 0.0083};
    const auto weights = zabrWeights<EqualWeights>(vols, Normal, {});
    BOOST_REQUIRE_EQUAL(weights.size(), vols.size());
    for (Real weight : weights)
        QL_CHECK_SMALL(weight - 1.0 / vols.size(), 1e-12);
}

BOOST_AUTO_TEST_CASE(testZabrLegacyWeight) {
    BOOST_TEST_MESSAGE("Testing the four-argument ZABR weight with additional parameters...");

    const Real strike = 0.02, forward = 0.03, stdDev = 0.6;
    const Real expected = blackFormulaStdDevDerivative(strike, forward, stdDev, 1.0);
    QuantLib::detail::ZabrSpecs<ZabrShortMaturityLognormal> specs;
    QL_DEPRECATED_DISABLE_WARNING
    const Real weight = specs.weight(strike, forward, stdDev, {});
    const Real withParams = specs.weight(strike, forward, stdDev, {1.0});
    QL_DEPRECATED_ENABLE_WARNING
    QL_CHECK_SMALL(weight - expected, 1e-12);
    QL_CHECK_SMALL(withParams - expected, 1e-12);
}

BOOST_AUTO_TEST_CASE(testZabrShortExpiryNormalCalibration) {
    BOOST_TEST_MESSAGE("Testing short-expiry ZABR calibration to normal volatilities...");

    const Time expiry = 0.25;
    const Rate forward = 0.03;
    const Volatility atmVol = 0.004;
    std::vector<Rate> strikes;
    std::vector<Volatility> vols;
    for (Spread s : {-0.02, -0.01, -0.005, 0.0, 0.005, 0.01, 0.02}) {
        strikes.push_back(forward + s);
        vols.push_back(atmVol + 4.0 * s * s);
    }

    ZabrInterpolation<ZabrLocalVolatility> fit(
        strikes.begin(), strikes.end(), vols.begin(), expiry, forward,
        atmVol / std::sqrt(forward), 0.5, 0.4, 0.0, 1.0,
        false, true, false, false, true, false, {}, {}, 0.0005, false, 10, Normal);
    fit.update();

    const std::vector<Real> params = {fit.alpha(), fit.beta(), fit.nu(), fit.rho(), fit.gamma()};
    const ZabrSmileSection<ZabrLocalVolatility> normal(expiry, forward, params, {}, 5, Normal);
    const ZabrSmileSection<ZabrLocalVolatility> lognormal(expiry, forward, params);
    for (Rate strike : strikes) {
        BOOST_TEST_CONTEXT("strike " << strike) {
            QL_CHECK_SMALL(fit(strike) - normal.volatility(strike), 1e-10);
            BOOST_CHECK_GE(lognormal.optionPrice(strike, Option::Put), 0.0);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
