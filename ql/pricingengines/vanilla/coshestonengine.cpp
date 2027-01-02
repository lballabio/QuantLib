/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2017 Klaus Spanderen
 Copyright (C) 2022 Ignacio Anguita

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

#include <ql/pricingengines/vanilla/coshestonengine.hpp>
#include <ql/math/functional.hpp>
#include <ql/models/equity/hestonsmallsigmaexpansion.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace QuantLib {

    namespace {

        // Overflow/underflow-safe complex modulus using only AAD-compatible primitives.
        inline Real scaledComplexNorm(Real re, Real im) {
            const Real ar = std::fabs(re);
            const Real ai = std::fabs(im);
            const Real scale = std::max<Real>(ar, ai);
            if (scale == 0.0)
                return Real(0.0);
            const Real sr = ar / scale;
            const Real si = ai / scale;
            return scale * std::sqrt(Real(sr * sr + si * si));
        }

        // Overflow/underflow-safe complex reciprocal 1 / (re + i*im).
        inline void complexReciprocal(Real re, Real im, Real& outRe, Real& outIm) {
            const Real ar = std::fabs(re);
            const Real ai = std::fabs(im);
            const Real scale = std::max<Real>(ar, ai);
            if (scale == 0.0) {
                outRe = std::numeric_limits<Real>::infinity();
                outIm = Real(0.0);
                return;
            }
            const Real sr = re / scale;
            const Real si = im / scale;
            const Real denom = sr * sr + si * si;
            outRe = (sr / denom) / scale;
            outIm = (-si / denom) / scale;
        }

    }

    COSHestonEngine::COSHestonEngine(
       const ext::shared_ptr<HestonModel>& model, Real L, Size N)
    : GenericModelEngine<HestonModel,
                         VanillaOption::arguments,
                         VanillaOption::results>(model),
    L_(L), N_(N),
    kappa_(model_->kappa()),
    theta_(model_->theta()),
    sigma_(model_->sigma()),
    rho_  (model_->rho())  ,
    v0_   (model_->v0()) { }


    void COSHestonEngine::update() {
        kappa_ = model_->kappa();
        theta_ = model_->theta();
        sigma_ = model_->sigma();
        rho_   = model_->rho();
        v0_    = model_->v0();

        GenericModelEngine<HestonModel,
                           VanillaOption::arguments,
                           VanillaOption::results>::update();
    }


    void COSHestonEngine::calculate() const {

        // this is a european option pricer
        QL_REQUIRE(arguments_.exercise->type() == Exercise::European,
                   "not an European option");

        // plain vanilla
        const ext::shared_ptr<PlainVanillaPayoff> payoff =
            ext::dynamic_pointer_cast<PlainVanillaPayoff>(arguments_.payoff);
        QL_REQUIRE(payoff, "non plain vanilla payoff given");

        const ext::shared_ptr<HestonProcess> process = model_->process();

        const Date maturityDate = arguments_.exercise->lastDate();
        const Time maturity = process->time(maturityDate);

        const Real cum1 = c1(maturity);
        const Real w = std::sqrt(Real(std::fabs(c2(maturity)))
            // the 4th order doesn't necessarily improve the precision
            // + std::sqrt(std::fabs(c4(maturity)))
        );

        const Real k = payoff->strike();
        const Real spot = process->s0()->value();
        QL_REQUIRE(spot > 0.0, "negative or null underlying given");

        const DiscountFactor df
            = process->riskFreeRate()->discount(maturityDate);
        const DiscountFactor qf
            = process->dividendYield()->discount(maturityDate);
        const Real fwd = spot*qf/df;
        const Real x = std::log(Real(fwd / k));

        const Real a = x + cum1 - L_*w;
        const Real b = x + cum1 + L_*w;
        
        // Check if it exceeds the truncation bound
        if (a >= 0.0 || b <= 0.0) {
            //returns lower/upper bounds
            if (payoff->optionType() == Option::Put)
                results_.value = std::max<Real>(-spot*qf + k*df, Real(0.0));
            else if (payoff->optionType() == Option::Call)
                results_.value = std::max<Real>(spot*qf - k*df, Real(0.0));
       	    else
                QL_FAIL("unknown payoff type");
            return;
        }
		

        const Real d = 1.0/(b-a);

        const Real expA = std::exp(a);
        const Real absA = std::fabs(a);
        const Real expm1AMinusA = (absA < 1e-4)
            ? Real(a * a * (0.5 + a * (1.0 / 6.0 + a * (1.0 / 24.0 + a * (1.0 / 120.0)))))
            : Real(std::expm1(a) - a);
        Real s = expm1AMinusA * d;

        const Real xMinusA = x - a;
        const Real twoD = 2.0 * d;
        const Real alpha = M_PI * d * a;
        const Real sinStep = std::sin(alpha);
        const Real cosStep = std::cos(alpha);
        Real sinNa = sinStep;
        Real cosNa = cosStep;

        for (Size n=1; n < N_; ++n) {
            const Real r = n*M_PI*d;
            if ((n & 63U) == 0U) {
                const Real ra = r * a;
                sinNa = std::sin(ra);
                cosNa = std::cos(ra);
            }
            const Real invDen = twoD / (r * (1.0 + r * r));
            const Real U_n = invDen * (r * (expA - cosNa) - sinNa);

            const std::complex<Real> lnPhi = lnChF(r, maturity);
            s += U_n * std::exp(lnPhi.real())
                 * std::cos(Real(lnPhi.imag() + r * xMinusA));

            const Real nextSin = sinNa * cosStep + cosNa * sinStep;
            const Real nextCos = cosNa * cosStep - sinNa * sinStep;
            sinNa = nextSin;
            cosNa = nextCos;
        }

        if (payoff->optionType() == Option::Put) {
            results_.value = k*df*s;
        } else if (payoff->optionType() == Option::Call) {
            results_.value = spot*qf - k*df*(1-s);
        }
        else {
            QL_FAIL("unknown payoff type");
}
    }

    Real COSHestonEngine::muT(Time t) const {
        return std::log(Real(
            model_->process()->dividendYield()->discount(t)
            / model_->process()->riskFreeRate()->discount(t)));
    }

    std::complex<Real> COSHestonEngine::lnChF(Real u, Real t) const {
        if (u == 0.0)
            return std::complex<Real>(Real(0.0), Real(0.0));

        // as sigma -> 0 the v0/sigma^2 and kappa*theta/sigma^2 prefactors
        // below multiply differences that themselves vanish like O(sigma^2),
        // so naive evaluation loses precision catastrophically; the
        // single-segment, zero-boundary expansion avoids this.
        if (sigma_ > 1e-6 || kappa_ < 1e-8) {
            const Real sigma2 = sigma_ * sigma_;
            const Real gr = kappa_;
            const Real gi = -rho_ * sigma_ * u;

            const Real d2r =
                gr * gr + (1.0 - rho_) * (1.0 + rho_) * u * u * sigma2;
            const Real d2i = u * sigma_ * (sigma_ - 2.0 * kappa_ * rho_);
            const Real maxD2 = std::max<Real>(std::fabs(d2r), std::fabs(d2i));
            const Real r = (maxD2 > 1e-140 && maxD2 < 1e140)
                ? Real(std::sqrt(Real(d2r * d2r + d2i * d2i)))
                : scaledComplexNorm(d2r, d2i);

            Real dr, di;
            if (d2r >= 0.0) {
                dr = std::sqrt(Real(0.5 * r + 0.5 * d2r));
                di = (dr > 0.0) ? Real(0.5 * d2i / dr) : Real(0.0);
            } else {
                const Real mag = std::sqrt(Real(0.5 * r - 0.5 * d2r));
                di = (d2i < 0.0) ? Real(-mag) : Real(mag);
                dr = (di != 0.0) ? Real(0.5 * d2i / di) : Real(0.0);
            }

            // B = g + D and invB = 1 / B
            const Real br = gr + dr;
            const Real bi = gi + di;
            const Real b2 = br * br + bi * bi;
            Real ibr, ibi;
            if (b2 > 1e-280 && b2 < 1e280) {
                const Real invB2 = 1.0 / b2;
                ibr = br * invB2;
                ibi = -bi * invB2;
            } else {
                complexReciprocal(br, bi, ibr, ibi);
            }

            // Cancellation-free A = g - D = -(u^2 + i*u) * sigma^2 / (g + D)
            const Real us2r = -u * u * sigma2;
            const Real us2i = -u * sigma2;
            Real ar, ai;
            if (us2r == 0.0 && us2i == 0.0) {
                ar = Real(0.0);
                ai = Real(0.0);
            } else {
                ar = us2r * ibr - us2i * ibi;
                ai = us2r * ibi + us2i * ibr;
            }

            // E = exp(-D * t)
            const Real er = std::exp(Real(-dr * t));
            const Real diT = -di * t;
            const Real eCos = std::cos(diT);
            const Real eSin = std::sin(diT);
            const Real expR = er * eCos;
            const Real expI = er * eSin;

            // M = B - A * E and invM = 1 / M
            const Real mr = br - (ar * expR - ai * expI);
            const Real mi = bi - (ar * expI + ai * expR);
            const Real m2 = mr * mr + mi * mi;
            Real imr, imi;
            if (m2 > 1e-280 && m2 < 1e280) {
                const Real invM2 = 1.0 / m2;
                imr = mr * invM2;
                imi = -mi * invM2;
            } else {
                complexReciprocal(mr, mi, imr, imi);
            }

            // term1 = -v0 * (u^2 + i*u) * (1 - E) / M
            const Real omEr = 1.0 - expR;
            const Real omEi = -expI;
            const Real ur = -v0_ * u * u;
            const Real ui = -v0_ * u;
            const Real nr = ur * omEr - ui * omEi;
            const Real ni = ur * omEi + ui * omEr;
            Real term1R, term1I;
            if ((nr == 0.0 && ni == 0.0) || (mr == 0.0 && mi == 0.0)) {
                term1R = Real(0.0);
                term1I = Real(0.0);
            } else {
                term1R = nr * imr - ni * imi;
                term1I = nr * imi + ni * imr;
            }

            // W = A * (1 - E) / (2 * D) = (1 - G*E)/(1 - G) - 1
            // 2 * log(1 + W) = log((1 + W_r)^2 + W_i^2) + 2i * atan2(W_i, 1 + W_r)
            Real wr, wi;
            if (ar == 0.0 && ai == 0.0) {
                wr = Real(0.0);
                wi = Real(0.0);
            } else {
                Real i2dr, i2di;
                if (r > 1e-280 && r < 1e280) {
                    const Real invD2 = 0.5 / r;
                    i2dr = dr * invD2;
                    i2di = -di * invD2;
                } else if (r == 0.0) {
                    i2dr = 0.0;
                    i2di = 0.0;
                } else {
                    complexReciprocal(Real(2.0 * dr), Real(2.0 * di), i2dr, i2di);
                }
                const Real aomR = ar * omEr - ai * omEi;
                const Real aomI = ar * omEi + ai * omEr;
                wr = aomR * i2dr - aomI * i2di;
                wi = aomR * i2di + aomI * i2dr;
            }
            const Real log1pWR =
                0.5 * std::log1p(Real(2.0 * wr + wr * wr + wi * wi));
            const Real log1pWI = std::atan2(wi, Real(1.0 + wr));

            const Real ktOverSigma2 = kappa_ * theta_ / sigma2;
            const Real term2R = ktOverSigma2 * (ar * t - 2.0 * log1pWR);
            const Real term2I = ktOverSigma2 * (ai * t - 2.0 * log1pWI);

            return std::complex<Real>(term1R + term2R, term1I + term2I);
        } else {
            const auto [Dc, Cc] = detail::hestonSmallSigmaStep(
                kappa_, theta_, sigma_, rho_, t,
                std::complex<Real>(u, 0.0), std::complex<Real>(0.0, 0.0));
            return v0_ * Dc + Cc;
        }
    }

    std::complex<Real> COSHestonEngine::chF(Real u, Real t) const {
        return std::exp(lnChF(u, t));
    }

   /*
    Mathematica program to calculate the n-th cumulant

    d[z_] := Sqrt[(kappa -i*rho*sigma*z)^2 + (z*z+i*z)*sigma^2]

    g[z_] := (kappa -i*rho*sigma*z - d[z])/(kappa -i*rho*sigma*z + d[z])

    phi[z_] := Exp[ v0/(sigma^2)*(1-Exp[-d[z]*t])/(1-g[z]*Exp[-d[z]*t])
        *(kappa -i*rho*sigma*z - d[z]) + kappa*theta/sigma^2
        *((kappa -i*rho*sigma*z-d[z])*t
          -2*Log[(1-g[z]*Exp[-d[z]*t])/(1-g[z]) ]) ]

    e[z_] := Log[phi[-i*z]]

    // for C++ formatting see
    // http://mathematica.stackexchange.com/questions/114175/cform-not-getting-exp-pow-log-functions
    cpp = RawBoxes[Replace[ToBoxes@#,
        InterpretationBox[a_, b_, c___] :>  With[{aa =
        StringReplace[ a, {"Sqrt" -> "std::sqrt", "Power(E," -> "std::exp(",
                           "Power" -> "std::pow"}]}, aa], {0, Infinity}]] &;

    c[n_] := cpp@CForm[FullSimplify[Derivative[n][e][0],
         kappa > 0 && theta > 0 && v0 > 0 && sigma > 0 &&
         rho [Element] {-1, 1} && i^2 == -1]]
    */

   Real COSHestonEngine::c1(Time t) const {
       return (-std::expm1(Real(-kappa_ * t)) * (theta_ - v0_)) / (2.0 * kappa_)
              - 0.5 * theta_ * t;
   }

   Real COSHestonEngine::c2(Time t) const {
        const Real sigma2 = sigma_*sigma_;
        const Real kappa2 = kappa_*kappa_;
        const Real kappa3 = kappa2*kappa_;
        const Real kt = kappa_ * t;
        const Real e1 = std::exp(Real(-kt));
        const Real em1 = std::expm1(Real(-kt));
        const Real em2 = std::expm1(Real(-2.0 * kt));
        const Real thMinusV0 = theta_ - v0_;
        const Real a0 = sigma2 * theta_ + 2.0 * kappa2 * thMinusV0
                      + 2.0 * kappa_ * rho_ * sigma_ * (v0_ - 2.0 * theta_);
        const Real a1OverK = -2.0 * kappa_ * rho_ * sigma_ * thMinusV0
                           + sigma2 * thMinusV0;
        const Real b1OverK = 8.0 * kappa2 * theta_
                           - 8.0 * kappa_ * rho_ * sigma_ * theta_
                           + 2.0 * sigma2 * theta_;

        return (em2 * sigma2 * (theta_ - 2.0 * v0_)
                + 4.0 * em1 * a0
                + kt * (4.0 * e1 * a1OverK + b1OverK))
               / (8.0 * kappa3);
   }

   Real COSHestonEngine::c3(Time t) const {
        const Real sigma2 = sigma_*sigma_;
        const Real sigma3 = sigma2*sigma_;
        const Real kappa2 = kappa_*kappa_;
        const Real kappa3 = kappa2*kappa_;
        const Real kappa4 = kappa3*kappa_;
        const Real rho2   = rho_*rho_;
        const Real e1     = std::exp(Real(-kappa_ * t));
        const Real e2     = e1 * e1;
        const Real e3     = e2 * e1;

       return
         -(sigma_*(e3*sigma3*(theta_ - 3*v0_) +
           (2*(-11*sigma3 -
           24*kappa4*rho_*t + 3*kappa_*sigma2*(20*rho_ +
           sigma_*t) - 6*kappa2*sigma_*(5 + 3*rho_*(4*rho_ + sigma_*t)) +
           12*kappa3*(sigma_*t + 2*rho_*(2 + rho_*sigma_*t)))*theta_ -
           6*(2*kappa_*rho_ - sigma_)*(4*kappa2 - 4*kappa_*rho_*sigma_ +
           sigma2)*v0_) + 6*e2*sigma_*(-2*kappa2*(-1 +
           rho_*sigma_*t)*(theta_ - 2*v0_) + sigma2*(theta_ - v0_) +
           kappa_*sigma_*(-4*rho_*theta_ + sigma_*t*theta_ + 6*rho_*v0_ - 2*sigma_*t*v0_)) +
           3*e1*(2*kappa_*sigma2*(-16*rho_*theta_ +
           sigma_*t*(3*theta_ - v0_)) + 8*kappa4*rho_*t*(-2 +
           rho_*sigma_*t)*(theta_ - v0_) + sigma3*(5*theta_ + v0_) +
           8*kappa3*(-(rho_*(4 + sigma2*t*t)*theta_) + 2*sigma_*t*(theta_ - v0_) +
           2*rho2*sigma_*t*(2*theta_ - v0_) + rho_*(2 +
           sigma2*t*t)*v0_) + 2*kappa2*sigma_*((8
           + 24*rho2 - 16*rho_*sigma_*t + sigma2*t*t)*theta_ - (8*rho2 -
           8*rho_*sigma_*t + sigma2*t*t)*v0_))))/(16.0*kappa_*kappa4);
   }

   Real COSHestonEngine::c4(Time t) const {
       const Real sigma2 = sigma_*sigma_;
       const Real sigma3 = sigma2*sigma_;
       const Real sigma4 = sigma2*sigma2;
       const Real kappa2 = kappa_*kappa_;
       const Real kappa3 = kappa2*kappa_;
       const Real kappa4 = kappa2*kappa2;
       const Real kappa5 = kappa2*kappa3;
       const Real kappa6 = kappa3*kappa3;
       const Real kappa7 = kappa4*kappa3;
        const Real rho2   = rho_*rho_;
        const Real rho3   = rho2*rho_;
        const Time t2     = t*t;
        const Time t3     = t2*t;
        const Real e1     = std::exp(Real(-kappa_ * t));
        const Real e2     = e1 * e1;
        const Real e3     = e2 * e1;
        const Real e4     = e2 * e2;

       return
           (sigma2*(e4*3*sigma4*(theta_ - 4*v0_) +
           3*((-93*sigma4 +
           64*kappa5*(t + 4*rho2*t) +
           4*kappa_*sigma3*(176*rho_ + 5*sigma_*t) -
           32*kappa2*sigma2*(11 + 50*rho2 +
           5*rho_*sigma_*t) + 32*kappa3*sigma_*(3*sigma_*t + 4*rho_*(10 +
           8*rho2 + 3*rho_*sigma_*t)) - 32*kappa4*(5 +
           4*rho_*(6*rho_ + (3 + 2*rho2)*sigma_*t)))*theta_ +
           4*(4*kappa2 - 4*kappa_*rho_*sigma_ +
           sigma2)*(4*kappa2*(1 + 4*rho2) -
           20*kappa_*rho_*sigma_ + 5*sigma2)*v0_) +
           24*e3*sigma2*(-2*kappa2*(-1 +
           rho_*sigma_*t)*(theta_ - 3*v0_) + sigma2*(theta_ - 2*v0_) +
           kappa_*sigma_*(-4*rho_*theta_ + sigma_*t*theta_ + 10*rho_*v0_ -
           3*sigma_*t*v0_)) + 12*e2*(sigma4*(7*theta_ -
           4*v0_) + 8*kappa4*(1 + 2*rho_*sigma_*t*(-2 +
           rho_*sigma_*t))*(theta_ - 2*v0_) +
           2*kappa_*sigma3*(-24*rho_*theta_ + 5*sigma_*t*theta_ +
           20*rho_*v0_ - 6*sigma_*t*v0_) + 4*kappa2*sigma2*((6
           + 20*rho2 - 14*rho_*sigma_*t +
           sigma2*t2)*theta_ - 2*(3 + 12*rho2 -
           10*rho_*sigma_*t + sigma2*t2)*v0_) +
           8*kappa3*sigma_*((3*sigma_*t + 2*rho_*(-4 + sigma_*t*(4*rho_ -
           sigma_*t)))*theta_ + 2*(-3*sigma_*t + 2*rho_*(3 + sigma_*t*(-3*rho_ +
           sigma_*t)))*v0_)) -
           8*e1*(16*kappa6*rho2*t2*(-3 + rho_*sigma_*t)*(theta_ - v0_) - 3*sigma4*(7*theta_ +
           2*v0_) + 2*kappa3*sigma_*((192*(rho_ + rho3) -
           6*(9 + 40*rho2)*sigma_*t + 42*rho_*sigma2*t2 -
           sigma3*t3)*theta_ + (-48*rho3 + 18*(1
           + 4*rho2)*sigma_*t - 24*rho_*sigma2*t2
           + sigma3*t3)*v0_) + 12*kappa4*((-4 -
           24*rho2 + 8*rho_*(4 + 3*rho2)*sigma_*t - (3 +
           14*rho2)*sigma2*t2 + rho_*sigma3*t3)*theta_ + (8*rho2 -
           8*rho_*(2 + rho2)*sigma_*t + (3 +
           8*rho2)*sigma2*t2 - rho_*sigma3*t3)*v0_) -
           6*kappa2*sigma2*((15 + 80*rho2 -
           35*rho_*sigma_*t + 2*sigma2*t2)*theta_ + (3 +
           sigma_*t*(7*rho_ - sigma_*t))*v0_) + 24*kappa5*t*((-2 +
           rho_*(4*sigma_*t + rho_*(-8 + sigma_*t*(4*rho_ - sigma_*t))))*theta_ + (2 +
           rho_*(-4*sigma_*t + rho_*(4 + sigma_*t*(-2*rho_ + sigma_*t))))*v0_) +
           3*kappa_*sigma3*(sigma_*t*(-9*theta_ + v0_) + 10*rho_*(6*theta_
           + v0_)))))/(64.0*kappa7);
   }

   Real COSHestonEngine::mu(Time t) const {
       return c1(t);
   }
   Real COSHestonEngine::var(Time t) const {
       return c2(t);
   }
   Real COSHestonEngine::skew(Time t) const {
       return c3(t)/std::pow(c2(t), 1.5);
   }
   Real COSHestonEngine::kurtosis(Time t) const {
       return c4(t)/squared(c2(t));
   }

}

