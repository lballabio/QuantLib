/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2013 Gary Kennedy
 Copyright (C) 2015, 2024 Peter Caspers
 Copyright (C) 2017 Klaus Spanderen
 Copyright (C) 2020 Marcin Rybacki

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
#include <ql/pricingengines/blackformula.hpp>
#include <ql/math/distributions/normaldistribution.hpp>
#include <cmath>
#include <iomanip>
#include <vector>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(BlackFormulaTests)

BOOST_AUTO_TEST_CASE(testBachelierImpliedVol) {

    BOOST_TEST_MESSAGE("Testing Bachelier implied vol...");

    Real forward = 1.0;
    Real bpvol = 0.01;
    Real tte = 10.0;
    Real stdDev = bpvol * std::sqrt(tte);
    Option::Type optionType = Option::Call;
    Real discount = 0.95;

    Real d[] = {-3.0, -2.0, -1.0, -0.5, 0.0, 0.5, 1.0, 2.0, 3.0};
    for (Real i : d) {


        Real strike = forward - i * bpvol * std::sqrt(tte);

        Real callPrem = bachelierBlackFormula(optionType, strike, forward, stdDev, discount);

        Real impliedBpVol = bachelierBlackFormulaImpliedVolChoi(optionType, strike, forward, tte,
                                                                callPrem, discount);

        if (std::fabs(bpvol - impliedBpVol) > 1.0e-12) {
            BOOST_ERROR("Failed, expected " << bpvol << " realised " << impliedBpVol);
        }

        Real impliedBpVolExact =
            bachelierBlackFormulaImpliedVol(optionType, strike, forward, tte, callPrem, discount);

        if (std::fabs(bpvol - impliedBpVolExact) > 1.0e-15) {
            BOOST_ERROR("Failed, expected " << bpvol << " realised " << impliedBpVolExact);
        }
    }
}

BOOST_AUTO_TEST_CASE(testChambersImpliedVol) {

    BOOST_TEST_MESSAGE("Testing Chambers-Nawalkha implied vol approximation...");

    Option::Type types[] = {Option::Call, Option::Put};
    Real displacements[] = {0.0000, 0.0010, 0.0050, 0.0100, 0.0200};
    Real forwards[] = {-0.0010, 0.0000, 0.0050, 0.0100, 0.0200, 0.0500};
    Real strikes[] = {-0.0100, -0.0050, -0.0010, 0.0000, 0.0010, 0.0050,
                      0.0100,  0.0200,  0.0500,  0.1000};
    Real stdDevs[] = {0.10, 0.15, 0.20, 0.30, 0.50, 0.60, 0.70,
                      0.80, 1.00, 1.50, 2.00};
    Real discounts[] = {1.00, 0.95, 0.80, 1.10};

    Real tol = 5.0E-4;

    for (auto& type : types) {
        for (Real& displacement : displacements) {
            for (Real& forward : forwards) {
                for (Real& strike : strikes) {
                    for (Real& stdDev : stdDevs) {
                        for (Real& discount : discounts) {
                            if (forward + displacement > 0.0 && strike + displacement > 0.0) {
                                Real premium = blackFormula(type, strike, forward, stdDev, discount,
                                                            displacement);
                                Real atmPremium = blackFormula(type, forward, forward, stdDev,
                                                               discount, displacement);
                                Real iStdDev = blackFormulaImpliedStdDevChambers(
                                    type, strike, forward, premium, atmPremium, discount,
                                    displacement);
                                Real moneyness = (strike + displacement) / (forward + displacement);
                                if(moneyness > 1.0) moneyness = 1.0 / moneyness;
                                Real error = (iStdDev - stdDev) / stdDev * moneyness;
                                if(error > tol)
                                    BOOST_ERROR("Failed to verify Chambers-Nawalkha "
                                                "approximation for "
                                                << type << " displacement=" << displacement
                                                << " forward=" << forward << " strike=" << strike
                                                << " discount=" << discount << " stddev=" << stdDev
                                                << " result=" << iStdDev
                                                << " exceeds maximum error tolerance");
                            }
                        }
                    }
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testRadoicicStefanicaImpliedVol) {

    BOOST_TEST_MESSAGE(
        "Testing Radoicic-Stefanica implied vol approximation...");

    const Time T = 1.7;
    const Rate r = 0.1;
    const DiscountFactor df = std::exp(-r*T);

    const Real forward = 100;

    const Volatility vol = 0.3;
    const Real stdDev = vol * std::sqrt(T);

    const Option::Type types[] = { Option::Call, Option::Put };
    const Real strikes[] = {
        50, 60, 70, 80, 90, 100, 110, 125, 150, 200, 300 };

    const Real tol = 0.02;

    for (Real strike : strikes) {
        for (auto type : types) {
            const auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);

            const Real marketValue = blackFormula(payoff, forward, stdDev, df);

            const Real estVol = blackFormulaImpliedStdDevApproximationRS(
                payoff, forward, marketValue, df) / std::sqrt(T);

            const Real error = std::fabs(estVol - vol);
            if (error > tol) {
                BOOST_ERROR("Failed to verify Radoicic-Stefanica"
                    "approximation for "
                    << type
                    << "\n forward     :" << forward
                    << "\n strike      :" << strike
                    << "\n discount    :" << df
                    << "\n implied vol :" << vol
                    << "\n result      :" << estVol
                    << "\n error       :" << error
                    << "\n tolerance   :" << tol);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testRadoicicStefanicaLowerBound) {

    BOOST_TEST_MESSAGE("Testing Radoicic-Stefanica lower bound...");

    // testing lower bound plot figure 3.1 from
    // "Tighter Bounds for Implied Volatility",
    // J. Gatheral, I. Matic, R. Radoicic, D. Stefanica
    // https://papers.ssrn.com/sol3/papers.cfm?abstract_id=2922742

    const Real forward = 1.0;
    const Real k = 1.2;

    for (Real s=0.17; s < 2.9; s+=0.01) {
        const Real strike = std::exp(k)*forward;
        const Real c = blackFormula(Option::Call, strike, forward, s);
        const Real estimate = blackFormulaImpliedStdDevApproximationRS(
            Option::Call, strike, forward, c);

        const Real error = s - estimate;
        if (std::isnan(estimate) || std::fabs(error) > 0.05) {
            BOOST_ERROR("Failed to lower bound Radoicic-Stefanica"
                "approximation for "
                << "\n forward     :" << forward
                << "\n strike      :" << k
                << "\n stdDev      :" << s
                << "\n result      :" << estimate
                << "\n error       :" << error);

        }

        if (c > 1e-6 && error < 0.0) {
            BOOST_ERROR("Failed to verify Radoicic-Stefanica is lower bound"
                    << "\n forward     :" << forward
                    << "\n strike      :" << k
                    << "\n stdDev      :" << s
                    << "\n result      :" << estimate
                    << "\n error       :" << error);
        }
    }
}

BOOST_AUTO_TEST_CASE(testImpliedVolAdaptiveSuccessiveOverRelaxation) {
    BOOST_TEST_MESSAGE("Testing implied volatility calculation via "
        "adaptive successive over-relaxation...");

    const DayCounter dc = Actual365Fixed();
    const Date today = Date(12, July, 2017);
    Settings::instance().evaluationDate() = today;

    const Date exerciseDate = today + Period(15, Months);
    const Time exerciseTime = dc.yearFraction(today, exerciseDate);

    const auto rTS = flatRate(0.10, dc);
    const auto qTS = flatRate(0.06, dc);

    const DiscountFactor df = rTS->discount(exerciseDate);

    const Volatility vol = 0.20;
    const Real stdDev = vol * std::sqrt(exerciseTime);

    const Real s0     = 100;
    const Real forward= s0 * qTS->discount(exerciseDate)/df;

    const Option::Type types[] = { Option::Call, Option::Put };
    const Real strikes[] = { 50, 60, 70, 80, 90, 100, 110, 125, 150, 200 };
    const Real displacements[] = { 0, 25, 50, 100};

    const Real tol = 1e-8;

    for (Real strike : strikes) {
        for (auto type : types) {
            const auto payoff = ext::make_shared<PlainVanillaPayoff>(type, strike);

            for (Real displacement : displacements) {

                const Real marketValue = blackFormula(payoff, forward, stdDev, df, displacement);

                const Real impliedStdDev = blackFormulaImpliedStdDevLiRS(
                    payoff, forward, marketValue, df, displacement,
                    Null<Real>(), 1.0, tol, 100);

                const Real error = std::fabs(impliedStdDev - stdDev);
                if (error > 10*tol) {
                    BOOST_ERROR("Failed to calculated implied volatility"
                                " with adaptive successive over-relaxation"
                            << "\n forward     :" << forward
                            << "\n strike      :" << strike
                            << "\n stdDev      :" << stdDev
                            << "\n displacement:" << displacement
                            << "\n result      :" << impliedStdDev
                            << "\n error       :" << error
                            << "\n tolerance   :" << tol);
                }
            }
        }
    }
}

void assertBlackFormulaForwardDerivative(
    Option::Type optionType,
    const std::vector<Real> &strikes,
    Real bpvol)
{
    Real forward = 1.0;
    Real tte = 10.0;
    Real stdDev = bpvol * std::sqrt(tte);
    Real discount = 0.95;
    Real displacement = 0.01;
    Real bump = 0.0001;
    Real epsilon = 1.e-10;
    std::string type = optionType == Option::Call ? "Call" : "Put";

    for (Real strike : strikes) {
        Real delta = blackFormulaForwardDerivative(optionType, strike, forward, stdDev, discount,
                                                   displacement);
        Real bumpedDelta = blackFormulaForwardDerivative(
            optionType, strike, forward + bump, stdDev, discount, displacement);

        Real basePremium = blackFormula(
            optionType, strike, forward, stdDev, discount, displacement);
        Real bumpedPremium = blackFormula(
            optionType, strike, forward + bump, stdDev, discount, displacement);
        Real deltaApprox = (bumpedPremium - basePremium) / bump;

        /*! Based on the Mean Value Theorem, the below inequality
            should hold for any function that is monotonic in the
            area of the bump.
         */
        bool success =
            (std::max(delta, bumpedDelta) + epsilon > deltaApprox)
            &&  (deltaApprox > std::min(delta, bumpedDelta) - epsilon);

        if (!success)
        {
            BOOST_ERROR("Failed to calculate the derivative of the"
                        " Black formula w.r.t. forward"
                        << "\n option type       :" << type
                        << "\n forward           :" << forward
                        << "\n strike            :" << strike
                        << "\n stdDev            :" << stdDev
                        << "\n displacement      :" << displacement
                        << "\n analytical delta  :" << delta
                        << "\n approximated delta:" << deltaApprox);
        }
    }
}

BOOST_AUTO_TEST_CASE(testBlackFormulaForwardDerivative) {

    BOOST_TEST_MESSAGE("Testing forward derivative of the Black formula...");

    std::vector<Real> strikes;
    strikes.push_back(0.1);
    strikes.push_back(0.5);
    strikes.push_back(1.0);
    strikes.push_back(2.0);
    strikes.push_back(3.0);
    const Real vol = 0.1;
    assertBlackFormulaForwardDerivative(Option::Call, strikes, vol);
    assertBlackFormulaForwardDerivative(Option::Put, strikes, vol);
}

BOOST_AUTO_TEST_CASE(testBlackFormulaForwardDerivativeWithZeroStrike) {

    BOOST_TEST_MESSAGE("Testing forward derivative of the Black formula "
        "with zero strike...");

    std::vector<Real> strikes;
    strikes.push_back(0.0);
    const Real vol = 0.1;
    assertBlackFormulaForwardDerivative(Option::Call, strikes, vol);
    assertBlackFormulaForwardDerivative(Option::Put, strikes, vol);
}

BOOST_AUTO_TEST_CASE(testBlackFormulaForwardDerivativeWithZeroVolatility) {

    BOOST_TEST_MESSAGE("Testing forward derivative of the Black formula "
        "with zero volatility...");

    std::vector<Real> strikes;
    strikes.push_back(0.1);
    strikes.push_back(0.5);
    strikes.push_back(1.0);
    strikes.push_back(2.0);
    strikes.push_back(3.0);
    const Real vol = 0.0;
    assertBlackFormulaForwardDerivative(Option::Call, strikes, vol);
    assertBlackFormulaForwardDerivative(Option::Put, strikes, vol);
}

void assertBachelierBlackFormulaForwardDerivative(
    Option::Type optionType,
    const std::vector<Real> &strikes,
    Real bpvol)
{
    Real forward = 1.0;
    Real tte = 10.0;
    Real stdDev = bpvol * std::sqrt(tte);
    Real discount = 0.95;
    Real bump = 0.0001;
    Real epsilon = 1.e-10;
    std::string type = optionType == Option::Call ? "Call" : "Put";

    for (Real strike : strikes) {
        Real delta =
            bachelierBlackFormulaForwardDerivative(optionType, strike, forward, stdDev, discount);
        Real bumpedDelta = bachelierBlackFormulaForwardDerivative(
            optionType, strike, forward + bump, stdDev, discount);

        Real basePremium = bachelierBlackFormula(
            optionType, strike, forward, stdDev, discount);
        Real bumpedPremium = bachelierBlackFormula(
            optionType, strike, forward + bump, stdDev, discount);
        Real deltaApprox = (bumpedPremium - basePremium) / bump;

        /*! Based on the Mean Value Theorem, the below inequality
            should hold for any function that is monotonic in the
            area of the bump.
         */
        bool success =
            (std::max(delta, bumpedDelta) + epsilon > deltaApprox)
            &&  (deltaApprox > std::min(delta, bumpedDelta) - epsilon);

        if (!success)
        {
            BOOST_ERROR("Failed to calculate the derivative of the"
                        " Bachelier Black formula w.r.t. forward"
                        << "\n option type       :" << type
                        << "\n forward           :" << forward
                        << "\n strike            :" << strike
                        << "\n stdDev            :" << stdDev
                        << "\n analytical delta  :" << delta
                        << "\n approximated delta:" << deltaApprox);
        }
    }
}

BOOST_AUTO_TEST_CASE(testBachelierBlackFormulaForwardDerivative) {

    BOOST_TEST_MESSAGE("Testing forward derivative of the "
        "Bachelier Black formula...");

    std::vector<Real> strikes;
    strikes.push_back(-3.0);
    strikes.push_back(-2.0);
    strikes.push_back(-1.0);
    strikes.push_back(-0.5);
    strikes.push_back(0.0);
    strikes.push_back(0.5);
    strikes.push_back(1.0);
    strikes.push_back(2.0);
    strikes.push_back(3.0);
    const Real vol = 0.001;
    assertBachelierBlackFormulaForwardDerivative(Option::Call, strikes, vol);
    assertBachelierBlackFormulaForwardDerivative(Option::Put, strikes, vol);
}

BOOST_AUTO_TEST_CASE(testBachelierBlackFormulaForwardDerivativeWithZeroVolatility) {

    BOOST_TEST_MESSAGE("Testing forward derivative of the Bachelier Black formula "
        "with zero volatility...");

    std::vector<Real> strikes;
    strikes.push_back(-3.0);
    strikes.push_back(-2.0);
    strikes.push_back(-1.0);
    strikes.push_back(-0.5);
    strikes.push_back(0.0);
    strikes.push_back(0.5);
    strikes.push_back(1.0);
    strikes.push_back(2.0);
    strikes.push_back(3.0);
    const Real vol = 0.0;
    assertBachelierBlackFormulaForwardDerivative(Option::Call, strikes, vol);
    assertBachelierBlackFormulaForwardDerivative(Option::Put, strikes, vol);
}

BOOST_AUTO_TEST_CASE(testItmProbabilitiesWithZeroVolatility) {

    BOOST_TEST_MESSAGE("Testing in-the-money probabilities with zero volatility...");

    // With zero standard deviation the probabilities must be the limit of the
    // formulas as the standard deviation goes to zero, i.e. 1 if the option is
    // in the money and 0 if it is out of the money.
    struct Case {
        Option::Type type;
        Real strike, forward;
    };
    const Case cases[] = {{Option::Call, 0.03, 0.05}, {Option::Call, 0.05, 0.03},
                          {Option::Put, 0.03, 0.05},  {Option::Put, 0.05, 0.03},
                          {Option::Call, 90.0, 100.0}, {Option::Put, 90.0, 100.0}};

    const Real tinyStdDev = 1.0e-8;
    for (const Case& c : cases) {
        Real theta = (c.type == Option::Call) ? 1.0 : -1.0;
        Real expected = (theta * (c.forward - c.strike) > 0.0) ? 1.0 : 0.0;

        Real results[] = {
            blackFormulaCashItmProbability(c.type, c.strike, c.forward, 0.0),
            blackFormulaAssetItmProbability(c.type, c.strike, c.forward, 0.0),
            bachelierBlackFormulaAssetItmProbability(c.type, c.strike, c.forward, 0.0)};
        Real limits[] = {
            blackFormulaCashItmProbability(c.type, c.strike, c.forward, tinyStdDev),
            blackFormulaAssetItmProbability(c.type, c.strike, c.forward, tinyStdDev),
            bachelierBlackFormulaAssetItmProbability(c.type, c.strike, c.forward, tinyStdDev)};
        const char* names[] = {"Black cash", "Black asset", "Bachelier asset"};

        for (Size i = 0; i < 3; ++i) {
            if (std::fabs(limits[i] - expected) > 1.0e-12)
                BOOST_FAIL("unexpected " << names[i] << " probability with tiny std dev");
            if (std::fabs(results[i] - expected) > 1.0e-12)
                BOOST_ERROR(names[i] << " in-the-money probability with zero std dev"
                            << "\n option type: " << c.type
                            << "\n strike:      " << c.strike
                            << "\n forward:     " << c.forward
                            << "\n calculated:  " << results[i]
                            << "\n expected:    " << expected);
        }
    }
}

BOOST_AUTO_TEST_CASE(testBachelierImpliedVolAtIntrinsic) {

    BOOST_TEST_MESSAGE("Testing Bachelier implied volatility for prices at intrinsic value...");

    // For a deep in-the-money option the Bachelier price rounds to the
    // intrinsic value, so the time value computed by the inversion can come
    // out a few ulps below zero.  Such a price must still invert instead of
    // being rejected as arbitrageable.
    const Real tte = 0.01;
    const Real vol = 1e-5;

    for (Real forward : {-0.01, 0.005, 0.05, 1.0}) {
        for (Real offset : {0.01, 0.03, 0.07}) {
            for (auto type : {Option::Call, Option::Put}) {
                const Real strike =
                    (type == Option::Call) ? Real(forward - offset) : Real(forward + offset);
                const Real price = bachelierBlackFormula(
                    type, strike, forward, vol * std::sqrt(tte));

                Real impliedVol = -1.0;
                BOOST_CHECK_NO_THROW(
                    impliedVol = bachelierBlackFormulaImpliedVol(
                        type, strike, forward, tte, price));
                BOOST_CHECK(impliedVol >= 0.0);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testBachelierImpliedVolJustAboveIntrinsic) {

    BOOST_TEST_MESSAGE("Testing Bachelier implied volatility for deep in-the-money "
                       "prices just above intrinsic value...");

    const Real tte = 1.0;
    const Real vol = 1.0;
    const Real stdDev = vol * std::sqrt(tte);

    Size inverted = 0;
    for (Real d = 7.0; d <= 7.6 + 1e-12; d += 0.05) {
        for (auto type : {Option::Call, Option::Put}) {
            const Real forward = 0.0;
            const Real strike = (type == Option::Call) ? Real(forward - d) : Real(forward + d);
            const Real intrinsic = d;
            const Real price = bachelierBlackFormula(type, strike, forward, stdDev);

            if (price > intrinsic) {
                const Real impliedVol =
                    bachelierBlackFormulaImpliedVol(type, strike, forward, tte, price);
                if (std::fabs(impliedVol / vol - 1.0) > 0.02)
                    BOOST_ERROR("implied vol " << impliedVol << " for d = " << d
                                << " differs from " << vol << " by more than 2%");
                ++inverted;
            }

            Real atIntrinsic = -1.0;
            BOOST_CHECK_NO_THROW(atIntrinsic = bachelierBlackFormulaImpliedVol(
                                     type, strike, forward, tte, intrinsic));
            BOOST_CHECK_EQUAL(atIntrinsic, 0.0);

            const Real belowIntrinsic = intrinsic * (1.0 - 4.0 * QL_EPSILON);
            Real belowResult = -1.0;
            BOOST_CHECK_NO_THROW(belowResult = bachelierBlackFormulaImpliedVol(
                                     type, strike, forward, tte, belowIntrinsic));
            BOOST_CHECK_EQUAL(belowResult, 0.0);
        }
    }
    if (inverted == 0)
        BOOST_ERROR("no deep in-the-money price above intrinsic was tested");
}

BOOST_AUTO_TEST_CASE(testBachelierImpliedVolJustAboveIntrinsicDiscounted) {

    BOOST_TEST_MESSAGE("Testing Bachelier implied volatility just above intrinsic "
                       "value with discounting...");

    const Real tte = 1.0;
    const Real vol = 1.0;
    const Real stdDev = vol * std::sqrt(tte);

    for (Real discount : {0.9, 0.95, 0.99}) {
        for (Real d = 7.0; d <= 7.6 + 1e-12; d += 0.05) {
            for (auto type : {Option::Call, Option::Put}) {
                const Real forward = 0.0;
                const Real strike = (type == Option::Call) ? Real(forward - d) : Real(forward + d);
                const Real price = bachelierBlackFormula(type, strike, forward, stdDev, discount);

                Real impliedVol = -1.0;
                BOOST_CHECK_NO_THROW(impliedVol = bachelierBlackFormulaImpliedVol(
                                         type, strike, forward, tte, price, discount));
                if (impliedVol != 0.0 && std::fabs(impliedVol / vol - 1.0) > 0.03)
                    BOOST_ERROR("implied vol " << impliedVol << " for d = " << d
                                << " and discount = " << discount << " differs from " << vol
                                << " by more than 3%");
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testDeepInTheMoneyPricesNotBelowIntrinsic) {

    BOOST_TEST_MESSAGE("Testing that deep in-the-money Black and Bachelier prices "
                       "are not below their intrinsic value...");

    // With a small enough standard deviation the cumulative normal
    // saturates and the price has to reduce to the discounted intrinsic
    // value exactly; a result a few ulps below it is rejected by the
    // no-arbitrage checks of the implied-volatility inversions.
    struct Case {
        Option::Type type;
        Real strike, forward;
    };
    const Case cases[] = {{Option::Call, 50.0, 100.0},    {Option::Put, 100.0, 50.0},
                          {Option::Call, 0.03, 0.05},     {Option::Put, 0.05, 0.03},
                          {Option::Call, 1000.0, 1234.5}, {Option::Put, 1234.5, 1000.0}};

    for (const Case& c : cases) {
        Real theta = (c.type == Option::Call) ? 1.0 : -1.0;
        Real moneyness = theta * (c.forward - c.strike);
        for (Real discount : {1.0, 0.97}) {
            Real intrinsic = discount * std::max(moneyness, 0.0);

            // both d1 and d2 are above 20
            Real black = blackFormula(c.type, c.strike, c.forward, 0.01, discount);
            if (black < intrinsic)
                BOOST_ERROR("Black price for strike " << c.strike << ", forward " << c.forward
                            << ", discount " << discount << " is below intrinsic by "
                            << intrinsic - black);

            // (forward - strike)/stdDev is 20
            Real bachelier =
                bachelierBlackFormula(c.type, c.strike, c.forward, moneyness / 20.0, discount);
            if (bachelier < intrinsic)
                BOOST_ERROR("Bachelier price for strike " << c.strike << ", forward "
                            << c.forward << ", discount " << discount
                            << " is below intrinsic by " << intrinsic - bachelier);
        }
    }
}


BOOST_AUTO_TEST_CASE(testImpliedStdDevApproximationRSStaysFinite) {
    BOOST_TEST_MESSAGE(
        "Testing RS implied-standard-deviation approximation away from the money...");

    const Real forward = 1.0;
    const Real discount = 1.0;

    for (Real ratio: {1.01, 1.1, 1.5, 2.0, 3.0, 5.0, 10.0}) {
        const Real strike = forward / ratio;
        for (Real stdDev: {0.01, 0.05, 0.1, 0.2, 0.4, 0.8, 1.5}) {
            for (auto type: {Option::Call, Option::Put}) {
                const Real price = blackFormula(type, strike, forward, stdDev, discount);
                const Real approx = blackFormulaImpliedStdDevApproximationRS(
                    type, strike, forward, price, discount);

                if (!std::isfinite(approx))
                    BOOST_ERROR("RS approximation is not finite"
                                << std::setprecision(16)
                                << "\n    forward:    " << forward
                                << "\n    strike:     " << strike
                                << "\n    std dev:    " << stdDev
                                << "\n    price:      " << price
                                << "\n    calculated: " << approx);

                if (approx < 0.0)
                    BOOST_ERROR("RS approximation is negative"
                                << std::setprecision(16)
                                << "\n    forward:    " << forward
                                << "\n    strike:     " << strike
                                << "\n    std dev:    " << stdDev
                                << "\n    calculated: " << approx);
            }
        }
    }
}


BOOST_AUTO_TEST_CASE(testImpliedStdDevLiRSAtIntrinsic) {
    BOOST_TEST_MESSAGE("Testing Li-RS implied standard deviation at intrinsic...");

    const Real forward = 1.0;
    const Real discount = 1.0;

    for (Real ratio: {1.5, 2.0, 5.0, 10.0}) {
        const Real strike = forward / ratio;
        for (Real stdDev: {1e-7, 1e-4, 0.01}) {
            const Real price = blackFormula(Option::Call, strike, forward, stdDev, discount);
            const Real expected = blackFormulaImpliedStdDev(Option::Call, strike, forward,
                                                            price, discount);
            if (expected != 0.0)
                continue;

            Real calculated;
            try {
                calculated = blackFormulaImpliedStdDevLiRS(Option::Call, strike, forward,
                                                           price, discount);
            } catch (const std::exception& e) {
                BOOST_ERROR("Li-RS threw where the price sits on intrinsic"
                            << std::setprecision(16)
                            << "\n    forward: " << forward
                            << "\n    strike:  " << strike
                            << "\n    std dev: " << stdDev
                            << "\n    price:   " << price
                            << "\n    error:   " << e.what());
                continue;
            }

            if (calculated != expected)
                BOOST_ERROR("failed to reproduce Li-RS implied standard deviation"
                            << std::setprecision(16)
                            << "\n    forward:    " << forward
                            << "\n    strike:     " << strike
                            << "\n    std dev:    " << stdDev
                            << "\n    calculated: " << calculated
                            << "\n    expected:   " << expected);
        }
    }
}

BOOST_AUTO_TEST_CASE(testImpliedStdDevLiRSNearTheMoney) {
    BOOST_TEST_MESSAGE("Testing Li-RS implied standard deviation near the money...");

    const Real forward = 1.0;

    for (Real displacement : {0.0, 0.5}) {
        for (Real discount : {1.0, 0.95}) {
            for (Real stdDev : {1e-4, 1e-5, 1e-6, 1e-7, 1e-8}) {
                for (Real logMoneyness : std::vector<Real>{0.0, 1e-3 * stdDev, -1e-3 * stdDev}) {
                    const Real strike =
                        (forward + displacement) * std::exp(-logMoneyness) - displacement;
                    for (auto type : {Option::Call, Option::Put}) {
                        const Real price =
                            blackFormula(type, strike, forward, stdDev, discount, displacement);

                        const Real approx = blackFormulaImpliedStdDevApproximationRS(
                            type, strike, forward, price, discount, displacement);
                        if (!std::isfinite(approx) || approx < 0.0)
                            BOOST_ERROR("RS approximation is not finite and non-negative"
                                        << std::setprecision(16) << "\n    type:         " << type
                                        << "\n    strike:       " << strike
                                        << "\n    std dev:      " << stdDev
                                        << "\n    discount:     " << discount
                                        << "\n    displacement: " << displacement
                                        << "\n    calculated:   " << approx);

                        Real calculated;
                        try {
                            calculated = blackFormulaImpliedStdDevLiRS(
                                type, strike, forward, price, discount, displacement, Null<Real>(),
                                1.0, 1e-6 * stdDev, 100);
                        } catch (const std::exception& e) {
                            BOOST_ERROR("Li-RS threw near the money"
                                        << std::setprecision(16) << "\n    type:         " << type
                                        << "\n    strike:       " << strike
                                        << "\n    std dev:      " << stdDev
                                        << "\n    discount:     " << discount
                                        << "\n    displacement: " << displacement
                                        << "\n    error:        " << e.what());
                            continue;
                        }

                        if (std::fabs(calculated - stdDev) > 1e-5 * stdDev)
                            BOOST_ERROR("failed to reproduce Li-RS implied standard deviation"
                                        << std::setprecision(16) << "\n    type:         " << type
                                        << "\n    strike:       " << strike
                                        << "\n    std dev:      " << stdDev
                                        << "\n    discount:     " << discount
                                        << "\n    displacement: " << displacement
                                        << "\n    calculated:   " << calculated);
                    }
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testBlackFormulaStdDevDerivativeAtTheMoneyZeroVol) {
    BOOST_TEST_MESSAGE(
        "Testing Black/Bachelier stdDev derivative (vega) at the money with "
        "zero volatility...");

    // Right-limit as stdDev->0+: 0 away from the money, discount*forward*phi(0)
    // (Black) or discount*phi(0) (Bachelier) at the money.
    Real forward = 100.0, discount = 0.9;
    Real phi0 = CumulativeNormalDistribution().derivative(0.0);
    Real blackAtm = discount * forward * phi0;
    Real bachelierAtm = discount * phi0;

    QL_CHECK_CLOSE(blackFormulaStdDevDerivative(forward, forward, 0.0, discount),
                   blackAtm, 1e-10);
    QL_CHECK_SMALL(blackFormulaStdDevDerivative(forward + 10.0, forward, 0.0, discount), 1e-12);
    QL_CHECK_CLOSE(bachelierBlackFormulaStdDevDerivative(forward, forward, 0.0, discount),
                   bachelierAtm, 1e-10);
    QL_CHECK_SMALL(
        bachelierBlackFormulaStdDevDerivative(forward + 10.0, forward, 0.0, discount), 1e-12);

    // Bachelier with a negative forward and strike
    QL_CHECK_CLOSE(bachelierBlackFormulaStdDevDerivative(-0.005, -0.005, 0.0, discount),
                   bachelierAtm, 1e-10);
    QL_CHECK_SMALL(bachelierBlackFormulaStdDevDerivative(-0.015, -0.005, 0.0, discount), 1e-12);

    // forward and strike a few ulps apart are at the money (close())
    Real nextStrike = forward * (1.0 + 1e-15);
    QL_CHECK_CLOSE(blackFormulaStdDevDerivative(forward, nextStrike, 0.0, discount),
                   blackAtm, 1e-10);
    QL_CHECK_CLOSE(bachelierBlackFormulaStdDevDerivative(forward, nextStrike, 0.0, discount),
                   bachelierAtm, 1e-10);
    // Bachelier at a zero forward and strike is at the money
    QL_CHECK_CLOSE(bachelierBlackFormulaStdDevDerivative(0.0, 0.0, 0.0, discount),
                   bachelierAtm, 1e-10);

    // displaced Black: the money-ness is judged on the shifted forward and strike
    QL_CHECK_CLOSE(blackFormulaStdDevDerivative(0.01, 0.01, 0.0, discount, 0.03),
                   discount * 0.04 * phi0, 1e-10);

    // continuity with the values at small positive stdDev
    QL_CHECK_CLOSE(blackFormulaStdDevDerivative(forward, forward, 1e-6, discount),
                   blackAtm, 1e-6);
}

BOOST_AUTO_TEST_CASE(testImpliedStdDevChambersAtTheMoneyZeroAtmPrice) {
    BOOST_TEST_MESSAGE("Testing Chambers implied stdDev at the money with zero "
                       "ATM price...");

    // With an ATM price of 0 the Brenner-Subrahmanyam seed is 0 and the second
    // derivative at stdDev 0 is exactly 0, so the first-order step is taken. The
    // derivative at the money is (forward + displacement)*phi(0) for the price
    // divided by the discount, giving
    // blackPrice / discount / ((forward + displacement) * phi(0)).
    Real forward = 100.0, discount = 0.95;
    Real phi0 = CumulativeNormalDistribution().derivative(0.0);
    for (Option::Type type : {Option::Call, Option::Put}) {
        for (Real displacement : std::vector<Real>{0.0, 0.01}) {
            for (Real stdDev : std::vector<Real>{0.005, 0.01, 0.02}) {
                Real price = discount * (forward + displacement) * phi0 * stdDev;
                Real implied = blackFormulaImpliedStdDevChambers(
                    type, forward, forward, price, 0.0, discount, displacement);
                QL_CHECK_CLOSE(implied, stdDev, 1e-10);
            }
        }
    }

    // A zero price at zero ATM price stays at stdDev 0.
    QL_CHECK_SMALL(blackFormulaImpliedStdDevChambers(
                       Option::Call, forward, forward, 0.0, 0.0, discount),
                   1e-14);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
