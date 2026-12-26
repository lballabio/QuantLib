/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2004 Ferdinando Ametrano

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

#include <ql/pricingengines/americanpayoffathit.hpp>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/math/integrals/gaussianquadratures.hpp>
#include <ql/mathconstants.hpp>
#include <cmath>

namespace QuantLib {

    namespace {

        // log N(x), with the asymptotic tail where N(x) underflows
        Real logCumNormal(Real x) {
            if (x > -30.0)
                return std::log(CumulativeNormalDistribution()(x));
            Real z2 = 1.0/(x*x);
            return -0.5*x*x - std::log(-x) - 0.5*std::log(M_TWOPI)
                + std::log1p(-z2*(1.0 - z2*(3.0 - 15.0*z2)));
        }

    }

    AmericanPayoffAtHit::AmericanPayoffAtHit(
         Real spot, DiscountFactor discount, DiscountFactor dividendDiscount,
         Real variance, const ext::shared_ptr<StrikedTypePayoff>& payoff)
    : spot_(spot), discount_(discount), dividendDiscount_(dividendDiscount),
      variance_(variance) {

        QL_REQUIRE(spot_>0.0,
                   "positive spot value required");

        QL_REQUIRE(discount_>0.0,
                   "positive discount required");

        QL_REQUIRE(dividendDiscount_>0.0,
                   "positive dividend discount required");

        QL_REQUIRE(variance_>=0.0,
                   "negative variance not allowed");

        stdDev_ = std::sqrt(variance_);

        Option::Type type   = payoff->optionType();
        strike_ = payoff->strike();


        log_H_S_ = std::log(strike_/spot_);

        Real n_d1, n_d2, cum_minus_d1, cum_minus_d2;
        Real lambdaSquared = 0.25;
        if (variance_>=QL_EPSILON) {
            if (discount_==0.0 && dividendDiscount_==0.0) {
                mu_     = - 0.5;
                lambda_ = 0.5;
            } else if (discount_==0.0) {
                QL_FAIL("null discount not handled yet");
            } else {
                mu_ = std::log(dividendDiscount_/discount_)/variance_ - 0.5;
                lambdaSquared = mu_*mu_-2.0*std::log(discount_)/variance_;
                complexLambda_ = lambdaSquared <= 0.0;
                lambda_ = complexLambda_ ? Real(0.0) : Real(std::sqrt(lambdaSquared));
            }
            D1_ = log_H_S_/stdDev_ + lambda_*stdDev_;
            D2_ = D1_ - 2.0*lambda_*stdDev_;
            CumulativeNormalDistribution f;
            cum_d1_ = f(D1_);
            cum_d2_ = f(D2_);
            // N(-d) directly, since 1 - N(d) loses the tail to cancellation
            cum_minus_d1 = f(-D1_);
            cum_minus_d2 = f(-D2_);
            n_d1 = f.derivative(D1_);
            n_d2 = f.derivative(D2_);
        } else {
            // not tested yet
            mu_ = std::log(dividendDiscount_/discount_)/variance_ - 0.5;
            lambdaSquared = mu_*mu_-2.0*std::log(discount_)/variance_;
            complexLambda_ = lambdaSquared <= 0.0;
            lambda_ = complexLambda_ ? Real(0.0) : Real(std::sqrt(lambdaSquared));
            if (log_H_S_>0) {
                cum_d1_= 1.0;
                cum_d2_= 1.0;
            } else {
                cum_d1_= 0.0;
                cum_d2_= 0.0;
            }
            n_d1 = 0.0;
            n_d2 = 0.0;
            cum_minus_d1 = 1.0 - cum_d1_;
            cum_minus_d2 = 1.0 - cum_d2_;
        }


        switch (type) {
            // up-and-in cash-(at-hit)-or-nothing option
            // a.k.a. american call with cash-or-nothing payoff
            case Option::Call:
                if (strike_>spot_) {
                    alpha_     = cum_minus_d1;//  N(-d1)
                    DalphaDd1_ =    -  n_d1;// -n( d1)
                    beta_      = cum_minus_d2;//  N(-d2)
                    DbetaDd2_  =    -  n_d2;// -n( d2)
                } else {
                    alpha_     = 0.5;
                    DalphaDd1_ = 0.0;
                    beta_      = 0.5;
                    DbetaDd2_  = 0.0;
                }
                break;
            // down-and-in cash-(at-hit)-or-nothing option
            // a.k.a. american put with cash-or-nothing payoff
            case Option::Put:
                if (strike_<spot_) {
                    alpha_     =     cum_d1_;//  N(d1)
                    DalphaDd1_ =       n_d1;//  n(d1)
                    beta_      =     cum_d2_;//  N(d2)
                    DbetaDd2_  =       n_d2;//  n(d2)
                } else {
                    alpha_     = 0.5;
                    DalphaDd1_ = 0.0;
                    beta_      = 0.5;
                    DbetaDd2_  = 0.0;
                }
                break;
            default:
                QL_FAIL("invalid option type");
         }


        muPlusLambda_  = mu_ + lambda_;
        muMinusLambda_ = mu_ - lambda_;
        inTheMoney_ = (type==Option::Call && strike_<spot_) ||
                      (type==Option::Put  && strike_>spot_);

        if (inTheMoney_) {
            forward_   = 1.0;
            X_         = 1.0;
            DXDstrike_ = 0.0;
        } else if (complexLambda_) {
            // at negative rates lambda can be imaginary; the two terms are
            // then complex conjugates, and each contributes the same real part
            calculateComplexTerm(type == Option::Call ? -1.0 : 1.0, Real(-lambdaSquared));
            forward_ = X_ = 1.0;
            alpha_ = beta_ = realPart_;
        } else {
            forward_   = std::pow(strike_/spot_, muPlusLambda_);
            X_         = std::pow(strike_/spot_, muMinusLambda_);
//            DXDstrike_ = ......;
            // at small variance a power can overflow where the probability it
            // multiplies underflows; the product is finite, so it is taken in logs
            Real sign = (type == Option::Call) ? -1.0 : 1.0;
            if (!std::isfinite(forward_) && variance_ >= QL_EPSILON) {
                alpha_ = std::exp(muPlusLambda_*log_H_S_ + logCumNormal(sign*D1_));
                DalphaDd1_ = sign * std::exp(muPlusLambda_*log_H_S_ - 0.5*D1_*D1_
                                             - 0.5*std::log(M_TWOPI));
                forward_ = 1.0;
            }
            if (!std::isfinite(X_) && variance_ >= QL_EPSILON) {
                beta_ = std::exp(muMinusLambda_*log_H_S_ + logCumNormal(sign*D2_));
                DbetaDd2_ = sign * std::exp(muMinusLambda_*log_H_S_ - 0.5*D2_*D2_
                                            - 0.5*std::log(M_TWOPI));
                X_ = 1.0;
            }
        }


        // Binary Cash-Or-Nothing payoff?
        ext::shared_ptr<CashOrNothingPayoff> coo =
            ext::dynamic_pointer_cast<CashOrNothingPayoff>(payoff);
        if (coo != nullptr) {
            K_ = coo->cashPayoff();
            DKDstrike_ = 0.0;
        }

        // Binary Asset-Or-Nothing payoff?
        ext::shared_ptr<AssetOrNothingPayoff> aoo =
            ext::dynamic_pointer_cast<AssetOrNothingPayoff>(payoff);
        if (aoo != nullptr) {
            if (inTheMoney_) {
                K_ = spot_;
                DKDstrike_ = 0.0;
            } else {
                K_ = aoo->strike();
                DKDstrike_ = 1.0;
            }
        }
    }


    /* With lambda = i*kappa, the first of the two conjugate terms is

           f = exp((mu + i*kappa)*h) * N(sign*(a + i*b))

       where h = log(H/S), a = h/stdDev and b = kappa*stdDev. The cumulative
       normal distribution is integrated from the real axis, along which the
       integrand is smooth: b*b is at most twice the absolute value of the
       logarithm of the discount.  Real and imaginary part are written in
       terms of real quantities, and the latter is divided by kappa so that
       the limit at kappa = 0 is regular.
    */
    void AmericanPayoffAtHit::calculateComplexTerm(Real sign, Real kappaSquared) {
        kappaSquared_ = kappaSquared;
        Real kappa = std::sqrt(kappaSquared_);
        Real a = log_H_S_/stdDev_;
        Real b = kappa*stdDev_;
        Real angle = kappa*log_H_S_;

        // the power (H/S)^mu is included in the exponents, since it might
        // overflow at small variance
        Real tail = std::exp(mu_*log_H_S_ + logCumNormal(sign*a));
        Real density = std::exp(mu_*log_H_S_ - 0.5*a*a - 0.5*std::log(M_TWOPI));

        // integrals over [0,1], mapped on the [-1,1] interval of the quadrature
        TabulatedGaussLegendre integral(20);
        Real sine = 0.5 * integral([&](Real x) -> Real {
            Real u = 0.5*(x + 1.0);
            return std::exp(0.5*b*b*u*u) * std::sin(angle*u);
        });
        Real cosine = 0.5 * integral([&](Real x) -> Real {
            Real u = 0.5*(x + 1.0);
            return std::exp(0.5*b*b*u*u) * std::cos(angle*u);
        });

        Real cumReal = tail + sign*density*b*sine;
        Real cumImag = sign*density*stdDev_*cosine;  // divided by kappa
        Real sineOverKappa = kappa > 0.0 ? Real(std::sin(angle)/kappa) : log_H_S_;

        realPart_ = std::cos(angle)*cumReal - kappaSquared_*sineOverKappa*cumImag;
        imagPart_ = sineOverKappa*cumReal + std::cos(angle)*cumImag;
        densityTerm_ = sign*density*std::exp(0.5*b*b)/stdDev_;
    }


    Real AmericanPayoffAtHit::delta() const {
        if (complexLambda_ && !inTheMoney_) {
            Real DvalueDh = 2.0*(mu_*realPart_ - kappaSquared_*imagPart_ + densityTerm_);
            return -K_*DvalueDh/spot_;
        }

        Real tempDelta = - spot_ * stdDev_;
        Real DalphaDs = DalphaDd1_/tempDelta;
        Real DbetaDs  = DbetaDd2_/tempDelta;

        Real DforwardDs, DXDs;
        if (inTheMoney_) {
            DforwardDs = 0.0;
            DXDs       = 0.0;
        } else {
            DforwardDs = -muPlusLambda_  * forward_ / spot_;
            DXDs       = -muMinusLambda_ * X_       / spot_;
        }

        return K_ * (
              DalphaDs * forward_ + alpha_ * DforwardDs
            + DbetaDs  * X_       + beta_  * DXDs
            );
    }


    Real AmericanPayoffAtHit::gamma() const {
        if (complexLambda_ && !inTheMoney_) {
            Real DvalueDh = 2.0*(mu_*realPart_ - kappaSquared_*imagPart_ + densityTerm_);
            Real D2valueDh2 = 2.0*((mu_*mu_ - kappaSquared_)*realPart_
                                   - 2.0*mu_*kappaSquared_*imagPart_
                                   + densityTerm_*(2.0*mu_ - log_H_S_/variance_));
            return K_*(DvalueDh + D2valueDh2)/(spot_*spot_);
        }

        Real tempDelta = - spot_ * stdDev_;
        Real DalphaDs = DalphaDd1_/tempDelta;
        Real DbetaDs  = DbetaDd2_/tempDelta;
        Real D2alphaDs2 = -DalphaDs/spot_*(1-D1_/stdDev_);
        Real D2betaDs2  = -DbetaDs /spot_*(1-D2_/stdDev_);

        Real DforwardDs, DXDs, D2forwardDs2, D2XDs2;
        if (inTheMoney_) {
            DforwardDs = 0.0;
            DXDs       = 0.0;
            D2forwardDs2 = 0.0;
            D2XDs2       = 0.0;
        } else {
            DforwardDs = -muPlusLambda_  * forward_ / spot_;
            DXDs       = -muMinusLambda_ * X_       / spot_;
            D2forwardDs2 = muPlusLambda_  * forward_ / (spot_*spot_)*(1+muPlusLambda_);
            D2XDs2       = muMinusLambda_ * X_       / (spot_*spot_)*(1+muMinusLambda_);
        }

        return K_ * (
              D2alphaDs2 * forward_   + DalphaDs * DforwardDs
            + DalphaDs   * DforwardDs + alpha_   * D2forwardDs2
            + D2betaDs2  * X_         + DbetaDs  * DXDs
            + DbetaDs    * DXDs       + beta_    * D2XDs2
            );

    }


    Real AmericanPayoffAtHit::rho(Time maturity) const {
        QL_REQUIRE(maturity>=0.0,
                   "negative maturity not allowed");

        if (inTheMoney_)
            return 0.0;  // the payoff is paid immediately

        if (complexLambda_)
            return 2.0*maturity*K_*log_H_S_/variance_ * (realPart_ + (1.0+mu_)*imagPart_);

        // actually D.Dr / T
        Real DalphaDr = -DalphaDd1_/(lambda_*stdDev_) * (1.0 + mu_);
        Real DbetaDr  =  DbetaDd2_ /(lambda_*stdDev_) * (1.0 + mu_);
        Real DforwardDr = forward_ * (1.0+(1.0+mu_)/lambda_) * log_H_S_ / variance_;
        Real DXDr       = X_       * (1.0-(1.0+mu_)/lambda_) * log_H_S_ / variance_;

        return maturity * K_ * (
              DalphaDr * forward_
            + alpha_   * DforwardDr
            + DbetaDr  * X_
            + beta_    * DXDr
            );
    }

}

