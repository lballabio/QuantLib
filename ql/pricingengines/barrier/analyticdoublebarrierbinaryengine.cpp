/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2015 Thema Consulting SA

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

#include <ql/exercise.hpp>
#include <ql/math/functional.hpp>
#include <ql/math/integrals/gaussianquadratures.hpp>
#include <ql/mathconstants.hpp>
#include <ql/pricingengines/barrier/analyticdoublebarrierbinaryengine.hpp>
#include <algorithm>
#include <cmath>
#include <utility>

namespace QuantLib {

    namespace {

        /* The value of the options can be written either as Hui's sine series,
           whose terms decrease as exp(-i^2 pi^2 v/(2 Z^2)) where v is the variance
           and Z = log(H/L) is the width of the corridor, or as a sum over the images
           of the spot across the barriers, whose terms decrease as
           exp(-2n(n-1) Z^2/v).  The former converges slowly for small v and the
           latter for large v; switching at v = Z^2/pi, the numbers of terms below
           are enough for full double precision in both cases.
        */
        constexpr int sineTerms = 8;
        constexpr int images = 4;

        Real switchVariance(Real Z) {
            return Z*Z/M_PI;
        }

        // exp(c) * N(-x), also when the first factor overflows and the second underflows
        Real scaledTail(Real c, Real x) {
            if (x < 30.0)
                return 0.5 * std::exp(c) * std::erfc(x*M_SQRT1_2);
            Real z2 = 1.0/(x*x);
            return std::exp(c - 0.5*x*x) * M_SQRT1_2 * 0.5 * M_2_SQRTPI / x
                * (1.0 - z2*(1.0 - z2*(3.0 - 15.0*z2)));
        }

        // exp(c) * (N(x2) - N(x1)) for x1 < x2
        Real scaledInterval(Real c, Real x1, Real x2) {
            if (x1 > 0.0)
                return scaledTail(c, x1) - scaledTail(c, x2);
            if (x2 < 0.0)
                return scaledTail(c, -x2) - scaledTail(c, -x1);
            return std::exp(c) - scaledTail(c, -x1) - scaledTail(c, x2);
        }

        /* Undiscounted probability that a Brownian motion starting at 0, with total
           variance v and total drift m, stays between l < 0 and u > 0.
           This is only used for v < switchVariance(u-l). */
        Real survivalProbability(Real l, Real u, Real m, Real v) {
            Real Z = u - l;
            Real stdDev = std::sqrt(v);
            Real sum = 0.0;
            for (int n = -images; n <= images; ++n) {
                for (Real sign : {1.0, -1.0}) {
                    // starting point of the image
                    Real x = sign > 0.0 ? Real(2.0*n*Z) : Real(2.0*(l + n*Z));
                    sum += sign * scaledInterval(m*x/v, (l-x-m)/stdDev, (u-x-m)/stdDev);
                }
            }
            return sum;
        }

        /* The integral between 0 and v of

               a/sqrt(2 pi s^3) * exp(alpha*d - a^2/(2s) + beta*s/2) ds

           for a >= d > 0 and beta = -(alpha^2 + rate), i.e., the value of a unit
           payment when a driftless Brownian motion first moves by a. */
        Real paymentAtHit(Real alpha, Real d, Real a, Real rate, Real v) {
            Real stdDev = std::sqrt(v);
            Real x = a/stdDev;
            Real beta = -squared(alpha) - rate;
            if (beta <= 0.0) {
                Real k = std::sqrt(-beta);
                // For small variances, k and alpha can be large and almost equal in
                // size; the one of alpha-k and alpha+k in which they would cancel out
                // is calculated from their product, i.e., -rate.
                Real difference = alpha > 0.0 ? Real(-rate/(alpha+k)) : Real(alpha-k);
                Real sum = alpha < 0.0 ? Real(-rate/(alpha-k)) : Real(alpha+k);
                return scaledTail(difference*d - k*(a-d), x - k*stdDev)
                     + scaledTail(sum*d + k*(a-d), x + k*stdDev);
            }

            Real c = alpha*d;
            // At negative rates, the two terms above can become complex conjugates.
            // The normal distribution is then integrated from the real axis, along
            // which the integrand is smooth.
            Real b = std::sqrt(beta)*stdDev;
            TabulatedGaussLegendre integral(20);
            Real sine = 0.5 * integral([&](Real y) -> Real {
                Real w = 0.5*(y + 1.0);
                return std::exp(0.5*b*b*w*w) * std::sin(x*b*(1.0 - w));
            });
            Real density = std::exp(c - 0.5*x*x) * M_SQRT1_2 * 0.5 * M_2_SQRTPI;
            return 2.0 * (std::cos(x*b)*scaledTail(c, x) + b*density*sine);
        }

    }

    // calc helper object
    class AnalyticDoubleBarrierBinaryEngine_helper
    {

    public:
        AnalyticDoubleBarrierBinaryEngine_helper(
             const ext::shared_ptr<GeneralizedBlackScholesProcess>& process,
             const ext::shared_ptr<CashOrNothingPayoff> &payoff,
             const DoubleBarrierOption::arguments &arguments):
        process_(process),
        payoff_(payoff),
        arguments_(arguments)
        {
        }

        Real payoffAtExpiry(Real spot, Real variance,
                            DoubleBarrier::Type barrierType);
        Real payoffKIKO(Real spot, Real variance,
                        DoubleBarrier::Type barrierType);

    private:

        const ext::shared_ptr<GeneralizedBlackScholesProcess>& process_;
        const ext::shared_ptr<CashOrNothingPayoff> &payoff_;
        const DoubleBarrierOption::arguments &arguments_;
    };


    // helper object methods
    Real AnalyticDoubleBarrierBinaryEngine_helper::payoffAtExpiry(
         Real spot, Real variance, DoubleBarrier::Type barrierType)
    {
        QL_REQUIRE(spot>0.0,
                   "positive spot value required");

        QL_REQUIRE(variance>0.0,
                   "positive variance required");

        Time residualTime = process_->time(arguments_.exercise->lastDate());
        QL_REQUIRE(residualTime>0.0,
                   "expiration time must be > 0");

        // Option::Type type   = payoff_->optionType(); // this is not used ?
        Real cash = payoff_->cashPayoff();
        Real barrier_lo = arguments_.barrier_lo;
        Real barrier_hi = arguments_.barrier_hi;

        Real sigmaq = variance/residualTime;
        Real r = process_->riskFreeRate()->zeroRate(residualTime, Continuous,
                                             NoFrequency);
        Real q = process_->dividendYield()->zeroRate(residualTime,
                                                   Continuous, NoFrequency);
        Real b = r - q;

        Real alpha = -0.5 * ( 2*b/sigmaq - 1);
        Real Z = std::log(barrier_hi / barrier_lo);
        Real log_S_L = std::log(spot / barrier_lo);
        Real log_S_H = std::log(spot / barrier_hi);

        Real tot = 0;
        if (variance < switchVariance(Z)) {
            tot = std::exp(-r*residualTime) *
                survivalProbability(-log_S_L, -log_S_H, -alpha*variance, variance);
        } else {
            Real beta = -squared(alpha) - 2 * r/sigmaq;
            for (int i = 1; i <= sineTerms; ++i) {
                Real a = i*M_PI/Z;
                // the powers of the spot are included in the exponent,
                // since they might overflow
                Real exponent = -0.5*(squared(a)-beta)*variance;
                Real term1 = std::exp(alpha*log_S_L + exponent);
                Real term2 = std::exp(alpha*log_S_H + exponent);
                tot += (2.0*a/Z) * (i % 2 == 0 ? Real(term1-term2) : Real(term1+term2)) /
                    (squared(alpha)+squared(a)) * std::sin(a*log_S_L);
            }
        }
        tot *= cash;

        if (barrierType == DoubleBarrier::KnockOut) {
           return std::max(tot, 0.0); // KO
        } else {
           Rate discount = process_->riskFreeRate()->discount(
                                             arguments_.exercise->lastDate());
           QL_REQUIRE(discount>0.0,
                        "positive discount required");
           return std::max(cash * discount - tot, 0.0); // KI
        }
    }

    // helper object methods
    Real AnalyticDoubleBarrierBinaryEngine_helper::payoffKIKO(
         Real spot, Real variance, DoubleBarrier::Type barrierType)
    {
        QL_REQUIRE(spot>0.0,
                   "positive spot value required");

        QL_REQUIRE(variance>0.0,
                   "positive variance required");

        Time residualTime = process_->time(arguments_.exercise->lastDate());
        QL_REQUIRE(residualTime>0.0,
                   "expiration time must be > 0");

        Real cash = payoff_->cashPayoff();
        Real barrier_lo = arguments_.barrier_lo;
        Real barrier_hi = arguments_.barrier_hi;

        Real sigmaq = variance/residualTime;
        Real r = process_->riskFreeRate()->zeroRate(residualTime, Continuous,
                                             NoFrequency);
        Real q = process_->dividendYield()->zeroRate(residualTime,
                                                   Continuous, NoFrequency);
        Real b = r - q;

        Real alpha = -0.5 * ( 2*b/sigmaq - 1);
        Real rate = 2 * r/sigmaq;
        Real beta = -squared(alpha) - rate;
        Real Z = std::log(barrier_hi / barrier_lo);

        // distance from the knock-in barrier; (spot/barrier)^alpha is exp(power*distance)
        Real distance, power;
        if (barrierType == DoubleBarrier::KIKO) {
            distance = std::log(spot / barrier_lo);
            power = alpha;
        } else {
            distance = std::log(barrier_hi / spot);
            power = -alpha;
        }

        // The payments at small variance are given by the images...
        Real v0 = std::min(variance, switchVariance(Z));
        Real tot = paymentAtHit(power, distance, distance, rate, v0);
        for (int n = 1; n <= images; ++n) {
            tot += paymentAtHit(power, distance, 2.0*n*Z + distance, rate, v0)
                 - paymentAtHit(power, distance, 2.0*n*Z - distance, rate, v0);
        }

        // ...and any later ones by the sine series.
        if (variance > v0) {
            for (int i = 1; i <= sineTerms; ++i) {
                Real a = i*M_PI/Z;
                Real decay = 0.5*(squared(a)-beta);
                Real y = decay*(variance-v0);
                // integral of exp(-decay*s) between v0 and variance
                Real integral = (y == 0.0 ? Real(variance-v0) : Real(-std::expm1(-y)/decay));
                tot += (a/Z) * std::sin(a*distance) *
                    std::exp(power*distance - decay*v0) * integral;
            }
        }

        return std::max(cash*tot, 0.0);
    }

    AnalyticDoubleBarrierBinaryEngine::AnalyticDoubleBarrierBinaryEngine(
        ext::shared_ptr<GeneralizedBlackScholesProcess> process)
    : process_(std::move(process)) {
        registerWith(process_);
    }

    void AnalyticDoubleBarrierBinaryEngine::calculate() const {

        if (arguments_.barrierType == DoubleBarrier::KIKO ||
            arguments_.barrierType == DoubleBarrier::KOKI) {
            ext::shared_ptr<AmericanExercise> ex =
                ext::dynamic_pointer_cast<AmericanExercise>(
                                                   arguments_.exercise);
            QL_REQUIRE(ex, "KIKO/KOKI options must have American exercise");
            QL_REQUIRE(ex->dates()[0] <=
                       process_->blackVolatility()->referenceDate(),
                       "American option with window exercise not handled yet");
        } else {
            ext::shared_ptr<EuropeanExercise> ex =
                ext::dynamic_pointer_cast<EuropeanExercise>(
                                                   arguments_.exercise);
            QL_REQUIRE(ex, "non-European exercise given");
        }
        ext::shared_ptr<CashOrNothingPayoff> payoff =
            ext::dynamic_pointer_cast<CashOrNothingPayoff>(arguments_.payoff);
        QL_REQUIRE(payoff, "a cash-or-nothing payoff must be given");

        Real spot = process_->stateVariable()->value();
        QL_REQUIRE(spot > 0.0, "negative or null underlying given");

        Real variance =
            process_->blackVolatility()->blackVariance(
                                             arguments_.exercise->lastDate(),
                                             payoff->strike());
        Real barrier_lo = arguments_.barrier_lo;
        Real barrier_hi = arguments_.barrier_hi;
        DoubleBarrier::Type barrierType = arguments_.barrierType;
        QL_REQUIRE(barrier_lo>0.0,
                   "positive low barrier value required");
        QL_REQUIRE(barrier_hi>0.0,
                   "positive high barrier value required");
        QL_REQUIRE(barrier_lo < barrier_hi,
                   "barrier_lo must be < barrier_hi");
        QL_REQUIRE(barrierType == DoubleBarrier::KnockIn ||
                   barrierType == DoubleBarrier::KnockOut ||
                   barrierType == DoubleBarrier::KIKO ||
                   barrierType == DoubleBarrier::KOKI,
                   "Unsupported barrier type");

        // degenerate cases
        switch (barrierType) {
          case DoubleBarrier::KnockOut:
            if (spot <= barrier_lo || spot >= barrier_hi) {
                // knocked out, no value
                results_.value = 0;
                results_.delta = 0;
                results_.gamma = 0;
                results_.vega = 0;
                results_.rho = 0;
                return;
            }
            break;

          case DoubleBarrier::KnockIn:
            if (spot <= barrier_lo || spot >= barrier_hi) {
                // knocked in - the exercise is European, so the cash is
                // paid at expiry
                const Date exerciseDate = arguments_.exercise->lastDate();
                const ext::shared_ptr<YieldTermStructure>& riskFreeRate =
                    *(process_->riskFreeRate());
                Time t = riskFreeRate->dayCounter().yearFraction(
                    riskFreeRate->referenceDate(), exerciseDate);
                results_.value = payoff->cashPayoff() * riskFreeRate->discount(exerciseDate);
                results_.delta = 0;
                results_.gamma = 0;
                results_.vega = 0;
                results_.rho = -t * results_.value;
                return;
            }
            break;

          case DoubleBarrier::KIKO:
            if (spot >= barrier_hi) {
                // knocked out, no value
                results_.value = 0;
                results_.delta = 0;
                results_.gamma = 0;
                results_.vega = 0;
                results_.rho = 0;
                return;
            } else if (spot <= barrier_lo) {
                // knocked in, pays
                results_.value = payoff->cashPayoff();
                results_.delta = 0;
                results_.gamma = 0;
                results_.vega = 0;
                results_.rho = 0;
                return;
            }
            break;

          case DoubleBarrier::KOKI:
            if (spot <= barrier_lo) {
                // knocked out, no value
                results_.value = 0;
                results_.delta = 0;
                results_.gamma = 0;
                results_.vega = 0;
                results_.rho = 0;
                return;
            } else if (spot >= barrier_hi) {
                // knocked in, pays
                results_.value = payoff->cashPayoff();
                results_.delta = 0;
                results_.gamma = 0;
                results_.vega = 0;
                results_.rho = 0;
                return;
            }
            break;
        }

        AnalyticDoubleBarrierBinaryEngine_helper helper(process_,
           payoff, arguments_);
        switch (barrierType)
        {
          case DoubleBarrier::KnockOut:
          case DoubleBarrier::KnockIn:
            results_.value = helper.payoffAtExpiry(spot, variance, barrierType);
            break;

          case DoubleBarrier::KIKO:
          case DoubleBarrier::KOKI:
            results_.value = helper.payoffKIKO(spot, variance, barrierType);
            break;
        }
    }

}

