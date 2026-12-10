/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2025 Raghav Subbarao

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

#include <algorithm>
#include <complex>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/math/matrix.hpp>
#include <ql/math/array.hpp>
#include <ql/math/matrixutilities/svd.hpp>
#include <ql/math/optimization/constraint.hpp>
#include <ql/math/optimization/costfunction.hpp>
#include <ql/math/optimization/endcriteria.hpp>
#include <ql/math/optimization/levenbergmarquardt.hpp>
#include <ql/math/optimization/problem.hpp>
#include <ql/math/solvers1d/brent.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/experimental/fxslv/smilesections/fxcostsmilesection.hpp>

namespace QuantLib {

    Integer CubicPolynomial::roots(std::vector<Real>& zeros)
    {
        Real pi = 3.14159265358979323846;
        const std::vector<Real> c = coefficients();
        if (c[3] == 0.0 || std::abs(c[3] / c[2]) < 1.0e-6)
        {
            quadratic q(c[2], c[1], c[0]);
            Real r1, r2;
            if (q.roots(r1, r2))
            {
                    zeros.clear();
                    zeros.push_back(r1);
                    zeros.push_back(r2);
                    return 2;
            }
        }

        Real B = c[2] / c[3], C = c[1] / c[3], D = c[0] / c[3];
        Real Q = (B * B - C * 3.0) / 9.0, QQQ = Q * Q * Q;
        Real R = (2.0 * B * B * B - 9.0 * B * C + 27.0 * D) / 54.0, RR = R * R;

        if (std::abs(RR - QQQ) < 1.0e-16)
        {
            // single repeated root
            zeros.clear();
            zeros.push_back(-std::pow(D, 1.0 / 3.0));
            return 3;
        }
        else if (RR <= QQQ)
        {
            // 3 real roots
            // sqrt and division is safe as RR >= 0 and QQQ > RR => QQQ > 0
            // The acos is also safe, since RR / QQQ < 1 => R / sqrt(QQQ) < 1
            Real theta = std::acos(R / std::sqrt(QQQ));

            // This is safe, since QQQ >= 0 => Q >= 0
            Real r1, r2, r3;
            r1 = r2 = r3 = -2.0 * std::sqrt(Q);
            r1 *= cos(theta / 3.0);
            r2 *= cos((theta + 2 * pi) / 3.0);
            r3 *= cos((theta - 2 * pi) / 3.0);

            r1 -= B / 3.0;
            r2 -= B / 3.0;
            r3 -= B / 3.0;

            zeros.clear();
            zeros.push_back(r1);
            zeros.push_back(r2);
            zeros.push_back(r3);
            return 3;
        }
        else
        {
            // 1 real root
            Real root;
            Real d = std::sqrt(RR - QQQ) - R;
            Real s = (d > 0) ? std::pow(d, 1.0 / 3.0) : -std::pow(-d, 1.0 / 3.0);
            if (std::fabs(s) < 1.0e-10)
            {
                d = -std::sqrt(RR - QQQ) - R;
                root = (d > 0) ? std::pow(d, 1.0 / 3.0) : -std::pow(-d, 1.0 / 3.0);
            }
            else
            {

                root = s + Q / s;
            }
            root -= B / 3.0;

            zeros.clear();
            zeros.push_back(root);
            return 1;
        }

        zeros.clear();
        return 0;
    }


    Integer QuarticPolynomial::roots(std::vector<Real>& zeros)
    {
        zeros.clear();
        const std::vector<Real> c = coefficients();

        if (c[4] == 0.0) {
            return CubicPolynomial(std::vector<Real>(c.begin() + 1, c.end())).roots(zeros);
        }

        Real B = c[3] / c[4], C = c[2] / c[4], D = c[1] / c[4], E = c[0] / c[4];
        Real BB = B * B;
        Real I = C - 0.375 * BB;
        Real J = D - B * C * 0.5 + BB * B * 0.125;
        Real K = E - B * D * 0.25 + C * BB * 0.0625 - BB * BB * 0.01171875;
        // the depressed quartic is u^4 + I * u^2 + J * u + K

        if (std::abs(J) < 1.0e-10) {
            // TODO: depressed equation is a biquadratic!
            quadratic quad(1.0, I, K);

            zeros.clear();
            if (quad.discriminant() < 0) {
                // no roots;
                return 0;
            }

            Real z1, z2;
            quad.roots(z1, z2);

            if (z1 > 0) {
                zeros.push_back(std::sqrt(z1) - 0.25 * B);
                zeros.push_back(-std::sqrt(z1) - 0.25 * B);
            }

            if (z2 > 0) {
                zeros.push_back(std::sqrt(z2) - 0.25 * B);
                zeros.push_back(-std::sqrt(z2) - 0.25 * B);
            }

            return zeros.size();
        }

        // create and solve cubic - this cubic is -J*J<0 at 0 and
        // tends to infinity as x-> infinity -> it has a positive root!
        CubicPolynomial p3(std::vector<Real>{-J * J, I * I - 4.0 * K, 2.0 * I, 1.0});

        std::vector<Real> z3;
        p3.roots(z3);

        const auto positive = std::find_if(z3.begin(), z3.end(), [](Real r) { return r >= 0.0; });
        QL_ENSURE(positive != z3.end(), "the resolvent cubic should have a non-negative root");
        Real z = *positive;

        Real p = std::sqrt(z);

        if (std::abs(p) < 1.0e-10) {
            zeros.push_back(-0.25 * B);
            return 1;

        }

        Real r = -p;
        Real q = (I + z - J / p) / 2.0;
        Real s = (I + z + J / p) / 2.0;

        quadratic quad1(1.0, p, q), quad2(1.0, r, s);

        Real z1, z2;
        if (quad1.discriminant() >= 0.0)
        {
            quad1.roots(z1, z2);
            zeros.push_back(z1 - 0.25 * B);
            zeros.push_back(z2 - 0.25 * B);
        }

        if (quad2.discriminant() >= 0.0) {
            quad2.roots(z1, z2);
            zeros.push_back(z1 - 0.25 * B);
            zeros.push_back(z2 - 0.25 * B);
        }

        return zeros.size();
    }


    // -----------------------------------------------------------------------
    //  fxCostSmileSection — constructors
    // -----------------------------------------------------------------------

    FxCostSmileSection::FxCostSmileSection(const Date& exerciseDate,
                                           const Handle<Quote>& spot,
                                           const ext::shared_ptr<FxSmileQuotes>& quotes,
                                           const Handle<YieldTermStructure>& foreignDiscount,
                                           const Handle<YieldTermStructure>& domesticDiscount,
                                           DeltaVolQuote::DeltaType deltaType,
                                           DeltaVolQuote::AtmType atmType,
                                           Real alpha,
                                           const DayCounter& dayCounter,
                                           const FxSettleConvention& settlement,
                                           const Date& referenceDate,
                                           bool weightedCalibrationFlag)
    : FxSmileSectionByStrike(exerciseDate, spot, quotes,
                             foreignDiscount, domesticDiscount,
                             deltaType, atmType, dayCounter, settlement, referenceDate),
        weightedCalibrationFlag_(weightedCalibrationFlag), alpha_(alpha)
    {
        QL_REQUIRE(alpha >= 0.0 && alpha <= 1.0, "alpha must be in [0,1], got " << alpha);
        params_.reserve(4);
    }

    FxCostSmileSection::FxCostSmileSection(Time exerciseTime,
                                           const Handle<Quote>& spot,
                                           const ext::shared_ptr<FxSmileQuotes>& quotes,
                                           const Handle<YieldTermStructure>& foreignDiscount,
                                           const Handle<YieldTermStructure>& domesticDiscount,
                                           DeltaVolQuote::DeltaType deltaType,
                                           DeltaVolQuote::AtmType atmType,
                                           Real alpha,
                                           const DayCounter& dayCounter,
                                           bool weightedCalibrationFlag)
    : FxSmileSectionByStrike(exerciseTime, spot, quotes,
                             foreignDiscount, domesticDiscount,
                             deltaType, atmType, dayCounter),
        weightedCalibrationFlag_(weightedCalibrationFlag), alpha_(alpha)
    {
        QL_REQUIRE(alpha >= 0.0 && alpha <= 1.0, "alpha must be in [0,1], got " << alpha);
        params_.reserve(4);
    }


    // -----------------------------------------------------------------------
    //  fxCostSmileSection — calibration (linear SVD, general alpha)
    // -----------------------------------------------------------------------

    Real FxCostSmileSection::calibrationWeight(const FxSmileTarget& target) const {
        return weightedCalibration() ? target.weight(*this) : 1.0;
    }

    Array FxCostSmileSection::initialParams() const
    {
        // Not used — calibration is algebraic (SVD).
        Array guess(4, 0.0);
        guess[0] = 1.0;
        return guess;
    }

    void FxCostSmileSection::calibrate() const {
        // Build the regressor matrix for the general-alpha cost equation.
        //
        // The cost equation at a quoted point with total vol w = sigma * sqrt(T) is:
        //
        //   Cgamma + 2*Ctheta*w^(1+alpha) - 2*Ceta*d+(w)*w^alpha + Comega*d+(w)*d-(w)*w^(2*alpha) = 0
        //
        // Columns: [Cgamma, Ctheta, Ceta, Comega]
        // Regressors: [1, 2*w^(1+a), -2*d+*w^a, d+*d-*w^(2a)]   (times optional weight)
        //
        // Note: d+ is used for the vanna regressor in both the standard and premium-adjusted
        // cases — this is consistent with the existing per-class behaviour preserved here.

        auto dp = [&](Real k, Real iw) { return std::log(fwd_ / k) / iw + iw / 2.; };
        auto dm = [&](Real k, Real iw) { return std::log(fwd_ / k) / iw - iw / 2.; };

        Real htau = std::sqrt(exerciseTime());

        std::vector<Real> ts;
        Real w, k, wt;
        CumulativeNormalDistribution f;

        for (Size i = 0; i < targets_.size(); i++) {
            // the closed form needs points on the smile (delta-vol quotes
            // or smile strangles); broker strangles are not points
            const auto point = targets_[i]->point(*this);
            QL_REQUIRE(point, "cost smile sections can only be calibrated to points on the "
                              "smile (delta-vol quotes or smile strangles), not to broker "
                              "strangles");
            k = point->first;
            w = point->second * htau;

            wt = weightedCalibration() ? f.derivative(dp(k, w)) : 1.0;

            ts.push_back(1.0 * wt);
            ts.push_back(2.0 * std::pow(w, 1.0 + alpha_) * wt);
            if (premiumAdjust()) {
                ts.push_back(-2.0 * dp(k, w) * std::pow(w, alpha_) * wt);
            } else {
                ts.push_back(-2.0 * dm(k, w) * std::pow(w, alpha_) * wt);
            }
            
            ts.push_back(dp(k, w) * dm(k, w) * std::pow(w, 2.0 * alpha_) * wt);
        }

        Matrix A(targets_.size(), 4, ts.begin(), ts.end());
        SVD svd(A);

        const Matrix V = svd.V();

        params_.clear();
        params_.push_back(1.0);
        params_.push_back(V(1, 3) / V(0, 3));
        params_.push_back(V(2, 3) / V(0, 3));
        params_.push_back(V(3, 3) / V(0, 3));
    }


    Real FxCostSmileSection::atmVolForwardSensitivity() const {
        calculate();
        const Real sqrtTau = std::sqrt(exerciseTime());
        const Real atmTotalVol = atmVol() * sqrtTau;
        return params_[2] / params_[0] * std::pow(atmTotalVol, alpha_) / sqrtTau;
    }


    Real FxCostSmileSection::impliedVolForwardSensitivity(Rate strike, Real) const {
        calculate();
        const Real totalVol = volByStrike(strike) * std::sqrt(exerciseTime());
        return std::pow(totalVol, alpha_) * params_[2] / params_[0];
    }


    // -----------------------------------------------------------------------
    //  fxCostSmileSection — Newton-Raphson vol by strike (general alpha)
    // -----------------------------------------------------------------------

    Volatility FxCostSmileSection::volByStrikeImpl(Real strike,
                                                   Real fwd,
                                                   Time tau,
                                                   const std::vector<Real>& params) const
    {
        // Solve f(rho) = 0 for total vol rho = sigma*sqrt(tau) at log-moneyness x = ln(F/K).
        //
        // The cost equation with d(rho) = c * rho^alpha dynamics is:
        //
        //   f(rho) = p0 + (2*p1 - s*p2)*rho^(1+a) - 2*p2*x*rho^(a-1)
        //          + p3*x^2*rho^(2a-2) - (p3/4)*rho^(2+2a)  =  0
        // => p3*x^2 - 2*p2*x*rho^(1-a) + p0*rho^(2-2a) + (2*p1 - s*p2)*rho^(3-a) - (p3/4)*rho^4
        //
        // where  s = -1 (standard, d- in vanna term) or +1 (premium-adjusted, d+ in vanna term).
        // p = [Cgamma, Ctheta, Ceta, Comega] normalised so that p0 = 1.

        Real x = std::log(fwd / strike);
        Real a = alpha_;
        Real s = premiumAdjust() ? 1.0 : -1.0;

        auto f = [&](Real rho) -> Real {
            return params[3] * x * x
                 - 2.0 * params[2] * x * std::pow(rho, 1.0 - a)
                 + params[0] * std::pow(rho, 2.0 - 2.0 * a)
                 + (2.0 * params[1] - s  * params[2]) * std::pow(rho, 3.0 - a)
                 - (params[3] / 4.0) * std::pow(rho, 4.0);
        };

        auto df = [&](Real rho) -> Real {
            return 2.0 * params[2] * x * (a - 1.0) * std::pow(rho, -a)
                 + 2.0 * params[0] * (1.0 - a) * std::pow(rho, 1.0 - 2.0 * a) 
                 + (2.0 * params[1] - s * params[2]) * (3.0 - a) * std::pow(rho, 2.0 - a)
                 - params[3] * std::pow(rho, 3.0);
        };

        // Start from the reference total vol.
        Real rho = referenceVol() * std::sqrt(tau);

        static const Size maxIter = 100;
        static const Real tol = 1.0e-12;

        for (Size i = 0; i < maxIter; ++i) {
            Real fval = f(rho);
            if (std::fabs(fval) < tol)
                break;
            Real dfval = df(rho);
            QL_REQUIRE(std::fabs(dfval) > 1.0e-20,
                       "near-zero derivative in Newton-Raphson for fxCostSmileSection");
            Real step = -fval / dfval;
            // Halve the step until rho stays strictly positive.
            while (rho + step <= 0.0)
                step *= 0.5;
            rho += step;
        }

        // the loop also ends on running out of iterations; never return a
        // vol that is not on the smile
        QL_ENSURE(std::fabs(f(rho)) < tol,
                  "Newton-Raphson for fxCostSmileSection did not converge at strike "
                      << strike << " after " << maxIter << " iterations: residual " << f(rho));

        return rho / std::sqrt(tau);
    }


    // -----------------------------------------------------------------------
    //  Greeks in the forward and total vol, and the costs' expected changes
    // -----------------------------------------------------------------------

    std::vector<Real> FxCostSmileSection::costs(Real gammaCost) const {
        QL_REQUIRE(gammaCost > 0.0, "gamma cost must be positive, got " << gammaCost);
        std::vector<Real> c = costs();
        const Real f = gammaCost / c[0];
        for (Real& x : c)
            x *= f;
        return c;
    }

    FxForwardGreeks FxCostSmileSection::costGreeks(const PlainVanillaPayoff& payoff,
                                                   bool forwardPremium,
                                                   Real notional,
                                                   bool notionalInForeignCurrency) const {
        return fwdBlackGreeks(payoff, forwardPremium, notional, notionalInForeignCurrency);
    }

    FxForwardGreeks FxCostSmileSection::fwdGreeks(const PlainVanillaPayoff& payoff,
                                                  bool forwardPremium,
                                                  Real notional,
                                                  bool notionalInForeignCurrency) const {
        const FxForwardGreeks b = fwdBlackGreeks(payoff, forwardPremium, notional, notionalInForeignCurrency);
        const std::vector<Real>& c = costs();
        QL_REQUIRE(c[3] != 0.0, "zero volga cost: no regression of the forward on the vol");
        const Real ra = std::pow(volByStrike(payoff.strike()) * std::sqrt(exerciseTime()), alpha_);
        FxForwardGreeks g;
        // E[d rho | df] = rho^alpha (C_eta / C_gamma) df into delta and gamma
        const Real f1 = ra * c[2] / c[0];
        g.delta = b.delta + b.theta * f1;
        g.gamma = b.gamma + b.vanna * f1 + b.volga * f1 * f1;
        // E[df | d rho] = C_eta / (C_omega rho^alpha) d rho into theta and volga
        const Real f2 = c[2] / (c[3] * ra);
        g.theta = b.theta + b.delta * f2;
        g.volga = b.volga + b.vanna * f2 + b.gamma * f2 * f2;
        g.vanna = b.vanna;
        return g;
    }

    std::vector<Real> FxCostSmileSection::dollarCosts(const PlainVanillaPayoff& payoff,
                                                      bool forwardPremium,
                                                      Real notional,
                                                      bool notionalInForeignCurrency,
                                                      Real gammaCost) const {
        const std::vector<Real> c = gammaCost == Null<Real>() ? costs() : costs(gammaCost);
        const FxForwardGreeks g = costGreeks(payoff, forwardPremium, notional, notionalInForeignCurrency);
        const Real ra = (alpha_ == 0.0 ? 1.0 :
                         std::pow(volByStrike(payoff.strike()) * std::sqrt(exerciseTime()), alpha_));
        const Real s = premiumAdjust() ? 1.0 : 0.0;
        return {c[0] * (g.gamma + s * g.delta), 
                c[1] * g.theta * ra, 
                c[2] * g.vanna * ra,
                c[3] * g.volga * ra * ra};
    }

    std::vector<Real> FxCostSmileSection::dollarCosts(Real strike,
                                                      bool forwardPremium,
                                                      Real notional,
                                                      bool notionalInForeignCurrency,
                                                      Real gammaCost) const {
        return dollarCosts(PlainVanillaPayoff(Option::Call, strike), forwardPremium, 
                           notional, notionalInForeignCurrency, gammaCost);
    }


    // -----------------------------------------------------------------------
    //  fxCostSmileSectionFlatDynamics — constructors (forward alpha=0)
    // -----------------------------------------------------------------------

    FxCostSmileSectionFlatDynamics::FxCostSmileSectionFlatDynamics(const Date& exerciseDate,
                                                                   const Handle<Quote>& spot,
                                                                   const ext::shared_ptr<FxSmileQuotes>& quotes,
                                                                   const Handle<YieldTermStructure>& foreignDiscount,
                                                                   const Handle<YieldTermStructure>& domesticDiscount,
                                                                   DeltaVolQuote::DeltaType deltaType,
                                                                   DeltaVolQuote::AtmType atmType,
                                                                   const DayCounter& dayCounter,
                                                                   const FxSettleConvention& settlement,
                                                                   const Date& referenceDate,
                                                                   bool weightedCalibrationFlag)
    : FxCostSmileSection(exerciseDate, spot, quotes,
                         foreignDiscount, domesticDiscount,
                         deltaType, atmType, 0.0,
                         dayCounter, settlement, referenceDate, weightedCalibrationFlag) {}

    FxCostSmileSectionFlatDynamics::FxCostSmileSectionFlatDynamics(Time exerciseTime,
                                                                   const Handle<Quote>& spot,
                                                                   const ext::shared_ptr<FxSmileQuotes>& quotes,
                                                                   const Handle<YieldTermStructure>& foreignDiscount,
                                                                   const Handle<YieldTermStructure>& domesticDiscount,
                                                                   DeltaVolQuote::DeltaType deltaType,
                                                                   DeltaVolQuote::AtmType atmType,
                                                                   const DayCounter& dayCounter,
                                                                   bool weightedCalibrationFlag)
    : FxCostSmileSection(exerciseTime, spot, quotes,
                         foreignDiscount, domesticDiscount,
                         deltaType, atmType, 0.0,
                         dayCounter, weightedCalibrationFlag) {}


    // -----------------------------------------------------------------------
    //  fxCostSmileSectionFlatDynamics — quartic vol by strike (alpha = 0)
    // -----------------------------------------------------------------------

    Volatility FxCostSmileSectionFlatDynamics::volByStrikeImpl(Real strike,
                                                               Real fwd,
                                                               Time tau,
                                                               const std::vector<Real>& params) const
    {
        Real x = std::log(fwd / strike);
        Integer s = premiumAdjust() ? 1 : -1;

        QuarticPolynomial q(std::vector<Real>{-x * x * params[3], 2 * x * params[2], -params[0],
                                    s * params[2] - 2 * params[1], params[3] / 4.});
        std::vector<Real> omega;
        q.roots(omega);

        // the first non-negative real root; which root to take when there
        // are several is an open question
        const auto root = std::find_if(omega.begin(), omega.end(), [](Real r) { return r >= 0.0; });
        QL_REQUIRE(root != omega.end(),
                   "cost equation has no non-negative real root at strike " << strike);
        Real w = *root;

        // improve root if necessary
        Real err = q(w);
        if (std::abs(err) > 1.0e-16) {
            Brent solver;
            w = solver.solve([&](Real x) { return q(x); }, 1e-16, w, w - 0.001 * std::sqrt(tau), w + 0.001 * std::sqrt(tau));
        }

        return w / std::sqrt(tau);
    }


    // -----------------------------------------------------------------------
    //  fxCostSmileSectionScaledDynamics — constructors (forward alpha=1)
    // -----------------------------------------------------------------------

    FxCostSmileSectionScaledDynamics::FxCostSmileSectionScaledDynamics(const Date& exerciseDate,
                                                                       const Handle<Quote>& spot,
                                                                       const ext::shared_ptr<FxSmileQuotes>& quotes,
                                                                       const Handle<YieldTermStructure>& foreignDiscount,
                                                                       const Handle<YieldTermStructure>& domesticDiscount,
                                                                       DeltaVolQuote::DeltaType deltaType,
                                                                       DeltaVolQuote::AtmType atmType,
                                                                       const DayCounter& dayCounter,
                                                                       const FxSettleConvention& settlement,
                                                                       const Date& referenceDate,
                                                                       bool weightedCalibrationFlag)
    : FxCostSmileSection(exerciseDate, spot, quotes,
                         foreignDiscount, domesticDiscount,
                         deltaType, atmType, 1.0,
                         dayCounter, settlement, referenceDate, weightedCalibrationFlag) {}

    FxCostSmileSectionScaledDynamics::FxCostSmileSectionScaledDynamics(Time exerciseTime,
                                                                       const Handle<Quote>& spot,
                                                                       const ext::shared_ptr<FxSmileQuotes>& quotes,
                                                                       const Handle<YieldTermStructure>& foreignDiscount,
                                                                       const Handle<YieldTermStructure>& domesticDiscount,
                                                                       DeltaVolQuote::DeltaType deltaType,
                                                                       DeltaVolQuote::AtmType atmType,
                                                                       const DayCounter& dayCounter,
                                                                       bool weightedCalibrationFlag)
    : FxCostSmileSection(exerciseTime, spot, quotes,
                         foreignDiscount, domesticDiscount,
                         deltaType, atmType, 1.0,
                         dayCounter, weightedCalibrationFlag) {}


    // -----------------------------------------------------------------------
    //  fxCostSmileSectionScaledDynamics — quadratic vol by strike (alpha = 1)
    // -----------------------------------------------------------------------

    Volatility FxCostSmileSectionScaledDynamics::volByStrikeImpl(Real strike,
                                                                 Real fwd,
                                                                 Time tau,
                                                                 const std::vector<Real>& params) const
    {
        Real x = std::log(fwd / strike);
        Integer s = premiumAdjust() ? 1 : -1;

        quadratic q(params[3] / 4., s * params[2] - 2 * params[1],
                    2 * x * params[2] - params[0] - x * x * params[3]);
        Real y, z;
        bool hasroots = q.roots(y, z);

        QL_REQUIRE(hasroots, "calibrated smile should have a real root");

        Real w = y;
        if (w < 0)
            w = z;

        return std::sqrt(w / tau);
    }

    // -----------------------------------------------------------------------
    //  Greeks in the forward and total vol, and the costs' expected changes
    // -----------------------------------------------------------------------

    FxForwardChanges FxStickyExpectedChanges::unconditional(bool bartlettAdj) const {
        FxForwardChanges m;
        m.delta = dfBar;
        m.gamma = df2Bar;
        m.theta = epsBar;
        m.vanna = epsBar * dfBar; // eps_b uncorrelated with df
        m.volga = eps2Bar;
        if (!bartlettAdj) {
            // slope greeks see eps_s = eps_b + alpha df
            m.theta += alpha * dfBar;
            m.vanna += alpha * df2Bar;
            m.volga += 2.0 * alpha * epsBar * dfBar + alpha * alpha * df2Bar;
        }
        return m;
    }

    FxForwardChanges FxStickyExpectedChanges::conditional(Real df, bool bartlettAdj) const {
        FxForwardChanges m;
        m.delta = df;
        m.gamma = df * df;
        m.theta = epsBar;
        m.vanna = epsBar * df;
        m.volga = eps2Bar;
        if (!bartlettAdj) {
            const Real adf = alpha * df;
            m.theta += adf;
            m.vanna += adf * df;
            m.volga += adf * (2.0 * epsBar + adf);
        }
        return m;
    }


    // -----------------------------------------------------------------------
    //  FxCostSmileSectionStickyDelta — constructors (forward alpha=0)
    // -----------------------------------------------------------------------

    FxCostSmileSectionStickyDelta::FxCostSmileSectionStickyDelta(const Date& exerciseDate,
                                                                 const Handle<Quote>& spot,
                                                                 const ext::shared_ptr<FxSmileQuotes>& quotes,
                                                                 const Handle<YieldTermStructure>& foreignDiscount,
                                                                 const Handle<YieldTermStructure>& domesticDiscount,
                                                                 DeltaVolQuote::DeltaType deltaType,
                                                                 DeltaVolQuote::AtmType atmType,
                                                                 const DayCounter& dayCounter,
                                                                 const FxSettleConvention& settlement,
                                                                 const Date& referenceDate,
                                                                 bool weightedCalibrationFlag)
    : FxCostSmileSection(exerciseDate, spot, quotes,
                         foreignDiscount, domesticDiscount,
                         deltaType, atmType, 0.0,
                         dayCounter, settlement, referenceDate, weightedCalibrationFlag) {}

    FxCostSmileSectionStickyDelta::FxCostSmileSectionStickyDelta(Time exerciseTime,
                                                                 const Handle<Quote>& spot,
                                                                 const ext::shared_ptr<FxSmileQuotes>& quotes,
                                                                 const Handle<YieldTermStructure>& foreignDiscount,
                                                                 const Handle<YieldTermStructure>& domesticDiscount,
                                                                 DeltaVolQuote::DeltaType deltaType,
                                                                 DeltaVolQuote::AtmType atmType,
                                                                 const DayCounter& dayCounter,
                                                                 bool weightedCalibrationFlag)
    : FxCostSmileSection(exerciseTime, spot, quotes,
                         foreignDiscount, domesticDiscount,
                         deltaType, atmType, 0.0,
                         dayCounter, weightedCalibrationFlag) {}


    Real FxCostSmileSectionStickyDelta::solvedRange(Time tau) const {
        // the range depends on the quotes only, so the smile does not depend
        // on a previous calibration
        return smileRange * referenceVol() * std::sqrt(tau);
    }

    ext::shared_ptr<const FxStickyDeltaSolver>
    FxCostSmileSectionStickyDelta::makeSolver(const std::vector<Real>& costs, Time tau) const {
        const Real range = solvedRange(tau);
        return ext::make_shared<const FxStickyDeltaSmileSolver>(costs, premiumAdjust(), 
                                                                -range, range);
    }

    Array FxCostSmileSectionStickyDelta::initialParams() const {
        // Linear fit of the cost equation at the quoted points, with the
        // slopes beta = dw/dlnK taken from finite differences of the quoted
        // smile.  With w = sigma sqrt(T) and d* = d+ (premium adjusted) or
        // d- (otherwise) the cost equation reads
        //
        //   Cgamma (1 + 2 beta d- + beta^2 d+ d-) + 2 w Ctheta
        //       - 2 (d* + beta d+ d-) Ceta + d+ d- Comega = 0
        //
        // Columns: [Cgamma, Ctheta, Ceta, Comega]   (times optional weight)

        const Real htau = std::sqrt(exerciseTime());

        std::vector<std::pair<Rate, Real>> points;  // (strike, total vol)
        for (const auto& target : targets_) {
            const auto point = target->point(*this);
            QL_REQUIRE(point, "cost smile sections can only be calibrated to points on the "
                              "smile (delta-vol quotes or smile strangles), not to broker "
                              "strangles");
            points.emplace_back(point->first, point->second * htau);
        }
        QL_REQUIRE(points.size() >= 4,
                   "at least four quotes needed for the sticky-delta cost model, "
                       << points.size() << " given");
        std::sort(points.begin(), points.end());

        auto discreteSlope = [&](Size i, Size j) {
            return (points[j].second - points[i].second) * (points[j].first + points[i].first) /
                   (2.0 * (points[j].first - points[i].first));
        };

        CumulativeNormalDistribution f;
        const Size n = points.size();
        std::vector<Real> ts;
        for (Size i = 0; i < n; ++i) {
            Real beta;
            if (i == 0)
                beta = discreteSlope(0, 1);
            else if (i == n - 1)
                beta = discreteSlope(n - 2, n - 1);
            else
                beta = (discreteSlope(i - 1, i) + discreteSlope(i, i + 1)) / 2.0;
            const Real k = points[i].first, w = points[i].second;
            const Real dp = std::log(fwd_ / k) / w + w / 2.0;
            const Real dm = dp - w;
            const Real dv = premiumAdjust() ? dp : dm;
            const Real wt = weightedCalibration() ? f.derivative(dp) : 1.0;

            ts.push_back(wt * (1.0 + 2.0 * beta * dm + beta * beta * dp * dm));
            ts.push_back(wt * 2.0 * w);
            ts.push_back(-wt * 2.0 * (dv + beta * dp * dm));
            ts.push_back(wt * dp * dm);
        }

        Matrix A(n, 4, ts.begin(), ts.end());
        SVD svd(A);
        const Matrix V = svd.V();

        return Array({1.0, V(1, 3) / V(0, 3), V(2, 3) / V(0, 3), V(3, 3) / V(0, 3)});
    }

    void FxCostSmileSectionStickyDelta::setParams(const Array& params) const {
        QL_REQUIRE(params.size() == 4, "four costs required, " << params.size() << " given");
        std::vector<Real> costs(params.begin(), params.end());
        // build the smile first, so that params_ and solver_ stay
        // consistent if the costs give no smile
        solver_ = makeSolver(costs, exerciseTime());
        params_ = std::move(costs);
    }

    Array FxCostSmileSectionStickyDelta::fittedParams() const {
        return Array({params_[1] / params_[0], params_[2] / params_[0], params_[3] / params_[0]});
    }

    void FxCostSmileSectionStickyDelta::setFittedParams(const Array& params) const {
        QL_REQUIRE(params.size() == 3, "three cost ratios required, " << params.size() << " given");
        setParams(Array({1.0, params[0], params[1], params[2]}));
    }

    void FxCostSmileSectionStickyDelta::calibrate() const {
        // As FxSmileSection::calibrate(), except that trial costs giving no
        // smile (no positive total vol at d- = 0) are penalised rather than
        // ending the fit.
        Array weights(targets_.size());
        for (Size i = 0; i < targets_.size(); ++i) {
            weights[i] = calibrationWeight(*targets_[i]);
            QL_REQUIRE(weights[i] > 0.0 && std::isfinite(weights[i]),
                       "calibration target " << i << " has an invalid weight: " << weights[i]);
        }

        // only the cost ratios matter, so fix C_gamma = 1 and search over
        // x = (C_theta, C_eta, C_omega) / C_gamma
        auto costs = [](const Array& x) { return Array({1.0, x[0], x[1], x[2]}); };

        auto residuals = [&](const Array& x) -> Array {
            Array r(targets_.size());
            try {
                setParams(costs(x));
                for (Size i = 0; i < targets_.size(); ++i)
                    r[i] = weights[i] * targets_[i]->residual(*this);
            } catch (Error&) {
                std::fill(r.begin(), r.end(), 1.0);
            }
            return r;
        };

        SimpleCostFunction<decltype(residuals)> costFunction(residuals);
        NoConstraint constraint;
        const Array guess = initialParams();
        Problem problem(costFunction, constraint,
                        Array({guess[1] / guess[0], guess[2] / guess[0], guess[3] / guess[0]}));
        LevenbergMarquardt lm;
        EndCriteria endCriteria(1000, 100, 1.0e-12, 1.0e-12, 1.0e-12);
        const EndCriteria::Type result = lm.minimize(problem, endCriteria);
        QL_ENSURE(EndCriteria::succeeded(result) || result == EndCriteria::FunctionEpsilonTooSmall,
                  "sticky-delta smile calibration did not converge: " << result);

        setParams(costs(problem.currentValue()));
    }

    Volatility FxCostSmileSectionStickyDelta::volByStrikeImpl(Real strike, Real fwd, Time tau, 
                                                              const std::vector<Real>& params) const {
        const Real x = std::log(fwd / strike);
        if (solver_ != nullptr && solver_->hasCosts(params))
            return solver_->totalVol(x) / std::sqrt(tau);
        // costs other than the current ones: integrate their smile
        return makeSolver(params, tau)->totalVol(x) / std::sqrt(tau);
    }

    Real FxCostSmileSectionStickyDelta::slope(Rate strike) const {
        calculate();
        return solver_->slope(std::log(fwd_ / strike));
    }

    Real FxCostSmileSectionStickyDelta::convexity(Rate strike) const {
        calculate();
        return solver_->convexity(std::log(fwd_ / strike));
    }

    Real FxCostSmileSectionStickyDelta::impliedVolForwardSensitivity(Rate strike, Real gammaCost) const {
        calculate();
        Real alpha;
        if (premiumAdjust()) {
            QL_REQUIRE(gammaCost != Null<Real>(),
                       "the dynamics of premium-adjusted sticky-delta costs need the gamma cost");
            alpha = expectedChanges(gammaCost).alpha;
        } else {
            alpha = params_[2] / params_[0];  // independent of the scale
        }
        return alpha - slope(strike);
    }

    Real FxCostSmileSectionStickyDelta::impliedVolForwardConvexity(Rate strike) const {
        return convexity(strike);
    }

    Real FxCostSmileSectionStickyDelta::volDerivative(Rate strike) const {
        // sigma = w(x) / sqrt(T) with x = ln(F/K), so dsigma/dK = beta / (K sqrt(T))
        return slope(strike) / (strike * std::sqrt(exerciseTime()));
    }

    // -----------------------------------------------------------------------
    //  Greeks in the forward and total vol, and the costs' expected changes
    // -----------------------------------------------------------------------
    
    FxForwardGreeks
    FxCostSmileSectionStickyDelta::costGreeks(const PlainVanillaPayoff& payoff,
                                              bool forwardPremium,
                                              Real notional,
                                              bool notionalInForeignCurrency) const {
        return fwdGreeks(payoff, forwardPremium, notional, notionalInForeignCurrency);
    }

    FxForwardGreeks FxCostSmileSectionStickyDelta::fwdGreeks(const PlainVanillaPayoff& payoff,
                                                             bool forwardPremium,
                                                             Real notional,
                                                             bool notionalInForeignCurrency) const {
        const FxForwardGreeks b = fwdBlackGreeks(payoff, forwardPremium, notional, notionalInForeignCurrency);
        const Real beta = slope(payoff.strike()), kappa = convexity(payoff.strike());
        FxForwardGreeks g;
        g.delta = b.delta - beta * b.theta;
        g.theta = b.theta;
        g.gamma = b.gamma - beta * b.vanna + beta * beta * b.volga + kappa * b.theta;
        g.vanna = b.vanna - 2.0 * beta * b.volga;
        g.volga = b.volga;
        return g;
    }

    FxForwardGreeks FxCostSmileSectionStickyDelta::fwdGreeks(const PlainVanillaPayoff& payoff,
                                                             bool forwardPremium,
                                                             Real notional,
                                                             bool notionalInForeignCurrency,
                                                             bool bartlettAdj,
                                                             Real gammaCost) const {
        FxForwardGreeks g = fwdGreeks(payoff, forwardPremium, notional, notionalInForeignCurrency);
        if (!bartlettAdj)
            return g;
        Real alpha;
        if (premiumAdjust()) {
            QL_REQUIRE(gammaCost != Null<Real>(),
                       "Bartlett greeks with premium-adjusted deltas need the gamma cost");
            alpha = expectedChanges(gammaCost).alpha;
        } else {
            alpha = costs()[2] / costs()[0]; // independent of the scale
        }
        // eps_s = eps_b + alpha df: the df-correlated vol move goes into delta and gamma
        g.delta += alpha * g.theta;
        g.gamma += alpha * g.vanna + alpha * alpha * g.volga;
        g.vanna += 2.0 * alpha * g.volga;
        return g;
    }

    
    FxStickyExpectedChanges FxCostSmileSectionStickyDelta::expectedChanges(Real gammaCost) const {
        const std::vector<Real> c = costs(gammaCost);
        const Real cg = c[0], ct = c[1], cv = c[2], cw = c[3];
        Real alpha, dfBar;
        if (premiumAdjust()) {
            // <df> = <df^2> = C_gamma: the drift of the forward in the foreign numeraire
            QL_REQUIRE(cg < 1.0, "with premium-adjusted deltas Var(df) = C_gamma (1 - C_gamma) "
                                 "needs a gamma cost below 1, got "
                                     << cg);
            alpha = (cv - cg * ct) / (cg * (1.0 - cg));
            dfBar = cg;
        } else {
            alpha = cv / cg;
            dfBar = 0.0;
        }
        return {alpha, dfBar, cg, ct - alpha * dfBar, cw - 2.0 * alpha * cv + alpha * alpha * cg};
    }

    FxForwardChanges FxCostSmileSectionStickyDelta::unconditionalChanges(Real gammaCost,
                                                                         bool bartlettAdj) const {
        return expectedChanges(gammaCost).unconditional(bartlettAdj);
    }

    FxForwardChanges FxCostSmileSectionStickyDelta::conditionalChanges(Real df, Real gammaCost,
                                                                       bool bartlettAdj) const {
        return expectedChanges(gammaCost).conditional(df, bartlettAdj);
    }


    // -----------------------------------------------------------------------
    //  FxCostSmileSectionStickyDeltaConvex
    // -----------------------------------------------------------------------

    FxCostSmileSectionStickyDeltaConvex::FxCostSmileSectionStickyDeltaConvex(
        const Date& exerciseDate,
        const Handle<Quote>& spot,
        const ext::shared_ptr<FxSmileQuotes>& quotes,
        const Handle<YieldTermStructure>& foreignDiscount,
        const Handle<YieldTermStructure>& domesticDiscount,
        DeltaVolQuote::DeltaType deltaType,
        DeltaVolQuote::AtmType atmType,
        const DayCounter& dayCounter,
        const FxSettleConvention& settlement,
        const Date& referenceDate,
        bool weightedCalibrationFlag)
    : FxCostSmileSectionStickyDelta(exerciseDate, spot, quotes, foreignDiscount, domesticDiscount,
                                    deltaType, atmType, dayCounter, settlement, referenceDate,
                                    weightedCalibrationFlag) {}

    FxCostSmileSectionStickyDeltaConvex::FxCostSmileSectionStickyDeltaConvex(
        Time exerciseTime,
        const Handle<Quote>& spot,
        const ext::shared_ptr<FxSmileQuotes>& quotes,
        const Handle<YieldTermStructure>& foreignDiscount,
        const Handle<YieldTermStructure>& domesticDiscount,
        DeltaVolQuote::DeltaType deltaType,
        DeltaVolQuote::AtmType atmType,
        const DayCounter& dayCounter,
        bool weightedCalibrationFlag)
    : FxCostSmileSectionStickyDelta(exerciseTime, spot, quotes, foreignDiscount, domesticDiscount,
                                    deltaType, atmType, dayCounter, weightedCalibrationFlag) {}

    ext::shared_ptr<const FxStickyDeltaSolver>
    FxCostSmileSectionStickyDeltaConvex::makeSolver(const std::vector<Real>& costs,
                                                    Time tau) const {
        const Real range = solvedRange(tau);
        return ext::make_shared<const FxStickyDeltaConvexSmileSolver>(costs, premiumAdjust(),
                                                                      -range, range);
    }

}
