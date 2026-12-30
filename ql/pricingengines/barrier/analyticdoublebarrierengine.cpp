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
#include <ql/instruments/payoffs.hpp>
#include <ql/pricingengines/barrier/analyticdoublebarrierbinaryengine.hpp>
#include <ql/pricingengines/barrier/analyticdoublebarrierengine.hpp>
#include <ql/pricingengines/blackcalculator.hpp>
#include <utility>

namespace QuantLib {

    namespace {

        /* Value of the rebate, which is paid at the first hit of either
           barrier for knock-outs and at expiry if neither barrier was hit
           for knock-ins (the same convention as the lattice and Monte
           Carlo engines). Both are double-barrier binary options.
        */
        Real rebateValue(const ext::shared_ptr<GeneralizedBlackScholesProcess>& process,
                         const DoubleBarrierOption::arguments& arguments) {
            auto payoff = ext::dynamic_pointer_cast<StrikedTypePayoff>(arguments.payoff);
            QL_REQUIRE(payoff, "non-striked payoff given");
            auto engine = ext::make_shared<AnalyticDoubleBarrierBinaryEngine>(process);
            // the binary engines only use the strike to pick the volatility;
            // use the option strike so that it's consistent with the option
            auto cash = ext::make_shared<CashOrNothingPayoff>(Option::Call, payoff->strike(),
                                                              arguments.rebate);
            const Date expiry = arguments.exercise->lastDate();

            if (arguments.barrierType == DoubleBarrier::KnockOut) {
                // paid when the lower barrier is hit before the upper one,
                // plus paid when the upper barrier is hit before the lower one
                auto atHit = ext::make_shared<AmericanExercise>(
                    process->blackVolatility()->referenceDate(), expiry);
                Real value = 0.0;
                for (auto type : {DoubleBarrier::KIKO, DoubleBarrier::KOKI}) {
                    DoubleBarrierOption touch(type, arguments.barrier_lo, arguments.barrier_hi,
                                              0.0, cash, atHit);
                    touch.setPricingEngine(engine);
                    value += touch.NPV();
                }
                return value;
            } else {
                // paid at expiry if neither barrier is hit
                DoubleBarrierOption noTouch(DoubleBarrier::KnockOut, arguments.barrier_lo,
                                            arguments.barrier_hi, 0.0, cash,
                                            ext::make_shared<EuropeanExercise>(expiry));
                noTouch.setPricingEngine(engine);
                return noTouch.NPV();
            }
        }

        /* Number of terms on each side after which the Ikeda-Kunitomo series
           can be truncated with an error below machine precision.

           For |n| >= m, the arguments of the cumulative normals are at least
           d = alpha (m-1) - a in absolute value, with alpha = 2 ln(U/L) / s,
           s the standard deviation and a = |bsigma| + s bounding the drift
           and volatility shifts; the weights are at most
           exp(gamma (m+1)) with gamma = (|mu1| + 2) ln(U/L).  We look for
           the smallest m at which the bound exp(-d^2/2 + gamma (m+1)) on
           each term is below machine precision and still decreasing in m;
           terms with |n| < m are then enough.  The returned value is the
           highest |n| to include.
        */
        int seriesTerms(Real logRatio, Real stdDev, Real bsigma, Real mu1) {
            const Real alpha = 2.0 * logRatio / stdDev;
            const Real a = std::fabs(bsigma) + stdDev;
            const Real gamma = (std::fabs(mu1) + 2.0) * logRatio;
            const Real threshold = -std::log(QL_EPSILON);
            // smallest d satisfying d^2/2 - gamma (m+1) >= threshold,
            // with m = (d + alpha + a) / alpha; it also ensures alpha d >= gamma
            const Real k = gamma / alpha;
            const Real d =
                k + std::sqrt(k * k + 2.0 * (gamma * (2.0 + a / alpha) + threshold));
            const Real m = (d + alpha + a) / alpha;
            const int maxTerms = 100000;
            QL_REQUIRE(m < maxTerms, "the double-barrier corridor is too narrow for the "
                                     "analytic series ("
                                         << m << " terms would be needed)");
            return static_cast<int>(m);
        }

    }

    AnalyticDoubleBarrierEngine::AnalyticDoubleBarrierEngine(
        ext::shared_ptr<GeneralizedBlackScholesProcess> process, int series)
    : process_(std::move(process)), series_(series) {
        registerWith(process_);
    }

    void AnalyticDoubleBarrierEngine::calculate() const {

        QL_REQUIRE(arguments_.exercise->type() == Exercise::European,
                   "this engine handles only european options");

        ext::shared_ptr<PlainVanillaPayoff> payoff =
            ext::dynamic_pointer_cast<PlainVanillaPayoff>(arguments_.payoff);
        QL_REQUIRE(payoff, "non-plain payoff given");

        Real strike = payoff->strike();
        QL_REQUIRE(strike>0.0,
                   "strike must be positive");

        Real spot = underlying();
        QL_REQUIRE(spot > 0.0, "negative or null underlying given");
        QL_REQUIRE(!triggered(spot), "barrier(s) already touched");

        DoubleBarrier::Type barrierType = arguments_.barrierType;

        if (triggered(spot)) {
           if (barrierType == DoubleBarrier::KnockIn)
               results_.value = vanillaEquivalent();  // knocked in
           else
               results_.value = 0.0;  // knocked out
        } else {
           switch (payoff->optionType()) {
             case Option::Call:
               switch (barrierType) {
                 case DoubleBarrier::KnockIn:
                   results_.value = callKI();
                   break;
                 case DoubleBarrier::KnockOut:
                   results_.value = callKO();
                   break;
                 case DoubleBarrier::KIKO:
                 case DoubleBarrier::KOKI:
                   QL_FAIL("unsupported double-barrier type: "
                           << barrierType);
                 default:
                   QL_FAIL("unknown double-barrier type: "
                           << barrierType);
               }
               break;
             case Option::Put:
               switch (barrierType) {
                 case DoubleBarrier::KnockIn:
                   results_.value = putKI();
                   break;
                 case DoubleBarrier::KnockOut:
                   results_.value = putKO();
                   break;
                 case DoubleBarrier::KIKO:
                 case DoubleBarrier::KOKI:
                   QL_FAIL("unsupported double-barrier type: "
                           << barrierType);
                 default:
                   QL_FAIL("unknown double-barrier type: "
                           << barrierType);
               }
               break;
             default:
               QL_FAIL("unknown type");
           }
           if (arguments_.rebate != 0.0)
               results_.value += rebateValue(process_, arguments_);
        }
    }


    Real AnalyticDoubleBarrierEngine::underlying() const {
        return process_->x0();
    }

    Real AnalyticDoubleBarrierEngine::strike() const {
        ext::shared_ptr<PlainVanillaPayoff> payoff =
            ext::dynamic_pointer_cast<PlainVanillaPayoff>(arguments_.payoff);
        QL_REQUIRE(payoff, "non-plain payoff given");
        return payoff->strike();
    }

    Time AnalyticDoubleBarrierEngine::residualTime() const {
        return process_->time(arguments_.exercise->lastDate());
    }

    Volatility AnalyticDoubleBarrierEngine::volatility() const {
        return process_->blackVolatility()->blackVol(residualTime(), strike());
    }

    Real AnalyticDoubleBarrierEngine::volatilitySquared() const {
        return volatility() * volatility();
    }

    Real AnalyticDoubleBarrierEngine::stdDeviation() const {
        return volatility() * std::sqrt(residualTime());
    }

    Real AnalyticDoubleBarrierEngine::barrierLo() const {
        return arguments_.barrier_lo;
    }

    Real AnalyticDoubleBarrierEngine::barrierHi() const {
        return arguments_.barrier_hi;
    }

    Rate AnalyticDoubleBarrierEngine::riskFreeRate() const {
        return process_->riskFreeRate()->zeroRate(residualTime(), Continuous,
                                                  NoFrequency);
    }

    DiscountFactor AnalyticDoubleBarrierEngine::riskFreeDiscount() const {
        return process_->riskFreeRate()->discount(residualTime());
    }

    Rate AnalyticDoubleBarrierEngine::dividendYield() const {
        return process_->dividendYield()->zeroRate(residualTime(),
                                                   Continuous, NoFrequency);
    }

    DiscountFactor AnalyticDoubleBarrierEngine::dividendDiscount() const {
        return process_->dividendYield()->discount(residualTime());
    }

    Rate AnalyticDoubleBarrierEngine::costOfCarry() const {
        return riskFreeRate() - dividendYield();
    }

    Real AnalyticDoubleBarrierEngine::vanillaEquivalent() const {
        // Call KI equates to vanilla - callKO
        ext::shared_ptr<StrikedTypePayoff> payoff =
            ext::dynamic_pointer_cast<StrikedTypePayoff>(arguments_.payoff);
        Real forwardPrice = underlying() * dividendDiscount() / riskFreeDiscount();
        BlackCalculator black(payoff, forwardPrice, stdDeviation(), riskFreeDiscount());
        Real vanilla = black.value();
        if (vanilla < 0.0)
           vanilla = 0.0;
        return vanilla;
    }

    Real AnalyticDoubleBarrierEngine::callKO() const {
       if (strike() >= barrierHi())
           return 0.0;
       // Integrate only over terminal spots inside the barriers; keep the payoff strike.
       const Real bound = std::max(strike(), barrierLo());
       // N.B. for flat barriers mu3=mu1 and mu2=0
       const Real mu1 = 2 * costOfCarry() / volatilitySquared() + 1;
       const Real stdDev = stdDeviation();
       const Real bsigma = (costOfCarry() + volatilitySquared() / 2.0) * residualTime() / stdDev;
       // logarithms are used to avoid overflowing powers of the barriers
       const Real lnR = std::log(barrierHi() / barrierLo());
       const Real lnSK = std::log(underlying() / bound);
       const Real lnSU = std::log(underlying() / barrierHi());
       const Real lnLS = std::log(barrierLo() / underlying());
       const Real lnL2SK = std::log(barrierLo() * barrierLo() / (underlying() * bound));
       const Real lnL2SU = std::log(barrierLo() * barrierLo() / (underlying() * barrierHi()));
       const int terms = std::max(series_, seriesTerms(lnR, stdDev, bsigma, mu1));

       Real acc1 = 0;
       Real acc2 = 0;
       for (int n = -terms ; n <= terms ; ++n) {
          const Real d1 = (lnSK + 2 * n * lnR) / stdDev + bsigma;
          const Real d2 = (lnSU + 2 * n * lnR) / stdDev + bsigma;
          const Real d3 = (lnL2SK - 2 * n * lnR) / stdDev + bsigma;
          const Real d4 = (lnL2SU - 2 * n * lnR) / stdDev + bsigma;
          // (U^n / L^n) and (L^(n+1) / (U^n S)), in logarithms
          const Real lnW1 = n * lnR;
          const Real lnW2 = lnLS - n * lnR;

          acc1 += std::exp(mu1 * lnW1) * (f_(d1) - f_(d2)) -
                  std::exp(mu1 * lnW2) * (f_(d3) - f_(d4));

          acc2 += std::exp((mu1 - 2) * lnW1) * (f_(d1 - stdDev) - f_(d2 - stdDev)) -
                  std::exp((mu1 - 2) * lnW2) * (f_(d3 - stdDev) - f_(d4 - stdDev));
       }

       Real rend = std::exp(-dividendYield() * residualTime());
       Real kov = underlying() * rend * acc1 - strike() * riskFreeDiscount() * acc2;
       return std::max(0.0, kov);
    }
    
    Real AnalyticDoubleBarrierEngine::callKI() const {
        // Call KI equates to vanilla - callKO
        return std::max(0.0, vanillaEquivalent() - callKO());
    }

    Real AnalyticDoubleBarrierEngine::putKO() const {
       if (strike() <= barrierLo())
           return 0.0;
       const Real bound = std::min(strike(), barrierHi());
       const Real mu1 = 2 * costOfCarry() / volatilitySquared() + 1;
       const Real stdDev = stdDeviation();
       const Real bsigma = (costOfCarry() + volatilitySquared() / 2.0) * residualTime() / stdDev;
       // logarithms are used to avoid overflowing powers of the barriers
       const Real lnR = std::log(barrierHi() / barrierLo());
       const Real lnSL = std::log(underlying() / barrierLo());
       const Real lnSK = std::log(underlying() / bound);
       const Real lnLS = std::log(barrierLo() / underlying());
       const Real lnL2SK = std::log(barrierLo() * barrierLo() / (underlying() * bound));
       const int terms = std::max(series_, seriesTerms(lnR, stdDev, bsigma, mu1));

       Real acc1 = 0;
       Real acc2 = 0;
       for (int n = -terms ; n <= terms ; ++n) {
          const Real y1 = (lnSL + 2 * n * lnR) / stdDev + bsigma;
          const Real y2 = (lnSK + 2 * n * lnR) / stdDev + bsigma;
          const Real y3 = (lnLS - 2 * n * lnR) / stdDev + bsigma;
          const Real y4 = (lnL2SK - 2 * n * lnR) / stdDev + bsigma;
          // (U^n / L^n) and (L^(n+1) / (U^n S)), in logarithms
          const Real lnW1 = n * lnR;
          const Real lnW2 = lnLS - n * lnR;

          acc1 += std::exp((mu1 - 2) * lnW1) * (f_(y1 - stdDev) - f_(y2 - stdDev)) -
                  std::exp((mu1 - 2) * lnW2) * (f_(y3 - stdDev) - f_(y4 - stdDev));

          acc2 += std::exp(mu1 * lnW1) * (f_(y1) - f_(y2)) -
                  std::exp(mu1 * lnW2) * (f_(y3) - f_(y4));
       }

       Real rend = std::exp(-dividendYield() * residualTime());
       Real kov = strike() * riskFreeDiscount() * acc1 - underlying() * rend  * acc2;
       return std::max(0.0, kov);
    }
    
    Real AnalyticDoubleBarrierEngine::putKI() const {
        // Put KI equates to vanilla - putKO
        return std::max(0.0, vanillaEquivalent() - putKO());
    }

    
}

