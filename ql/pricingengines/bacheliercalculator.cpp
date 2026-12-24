/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*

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

#include <ql/math/comparison.hpp>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/pricingengines/bacheliercalculator.hpp>

namespace QuantLib {

    class BachelierCalculator::Calculator : public AcyclicVisitor,
                                        public Visitor<Payoff>,
                                        public Visitor<PlainVanillaPayoff>,
                                        public Visitor<CashOrNothingPayoff>,
                                        public Visitor<AssetOrNothingPayoff>,
                                        public Visitor<GapPayoff> {
      private:
        BachelierCalculator& bachelier_;

      public:
        explicit Calculator(BachelierCalculator& bachelier) : bachelier_(bachelier) {}
        void visit(Payoff&) override;
        void visit(PlainVanillaPayoff&) override;
        void visit(CashOrNothingPayoff&) override;
        void visit(AssetOrNothingPayoff&) override;
        void visit(GapPayoff&) override;
    };


    BachelierCalculator::BachelierCalculator(const ext::shared_ptr<StrikedTypePayoff>& p,
                                     Real forward,
                                     Real stdDev,
                                     Real discount)
    : strike_(p->strike()), forward_(forward), stdDev_(stdDev),
      discount_(discount), variance_(stdDev*stdDev) {
        initialize(p);
    }

    BachelierCalculator::BachelierCalculator(
        Option::Type optionType, Real strike, Real forward, Real stdDev, Real discount)
    : strike_(strike), forward_(forward), stdDev_(stdDev),
      discount_(discount), variance_(stdDev*stdDev) {
        initialize(ext::make_shared<PlainVanillaPayoff>(optionType, strike));
    }

    void BachelierCalculator::initialize(const ext::shared_ptr<StrikedTypePayoff>& p) {
        QL_REQUIRE(stdDev_ >= 0.0, "stdDev (" << stdDev_ << ") must be non-negative");
        QL_REQUIRE(discount_ > 0.0, "discount (" << discount_ << ") must be positive");

        // For Bachelier model, we use d = (F - K) / σ instead of the Black-Scholes d1, d2
        if (stdDev_ >= QL_EPSILON) {
            // Bachelier d parameter: d = (F - K) / σ
            d_ = (forward_ - strike_) / stdDev_;
            
            CumulativeNormalDistribution f;
            cum_d_ = f(d_);
            n_d_ = f.derivative(d_);
        } else {
            // When volatility is zero
            if (close(forward_, strike_)) {
                d_ = 0;
                cum_d_ = 0.5;
                n_d_ = M_SQRT_2 * M_1_SQRTPI;
            } else if (forward_ > strike_) {
                d_ = QL_MAX_REAL;
                cum_d_ = 1.0;
                n_d_ = 0.0;
            } else {
                d_ = QL_MIN_REAL;
                cum_d_ = 0.0;
                n_d_ = 0.0;
            }
        }

        optionType_ = p->optionType();
        x_ = strike_;
        DxDstrike_ = 1.0;
        DxDs_ = 0.0;

        // All supported payoffs are combinations of an asset-or-nothing and a
        // cash-or-nothing payoff struck at K, and their value is
        //
        //     discount * (forward * alpha + stdDev * DalphaDd + x * beta)
        //
        // The stdDev * DalphaDd term comes from the asset-or-nothing part, as
        // E[F_T 1{F_T > K}] = F*N(d) + stdDev*n(d), and has no counterpart in
        // the Black formula. For a plain vanilla payoff, x = K and
        // Call: alpha = N(d),   beta = -N(d)
        // Put:  alpha = -N(-d), beta = N(-d)

        switch (optionType_) {
            case Option::Call:
                alpha_ = cum_d_;        // N(d)
                DalphaDd_ = n_d_;       // n(d)
                beta_ = -cum_d_;        // -N(d) - base part
                DbetaDd_ = -n_d_;       // -n(d)
                break;
            case Option::Put:
                alpha_ = cum_d_ - 1.0;  // N(d) - 1 = -N(-d)
                DalphaDd_ = n_d_;       // n(d)
                beta_ = 1.0 - cum_d_;   // 1 - N(d) = N(-d)
                DbetaDd_ = -n_d_;       // -n(d)
                break;
            default:
                QL_FAIL("invalid option type");
        }

        // now dispatch on type.
        Calculator calc(*this);
        p->accept(calc);

        // K*DalphaDd + x*DbetaDd, i.e., n(d) times the jump of the payoff at
        // the strike. It enters every derivative divided by stdDev; it is
        // written so that it is exactly zero for continuous payoffs.
        jump_ = (strike_ - x_) * DalphaDd_ + x_ * (DalphaDd_ + DbetaDd_);
    }

    void BachelierCalculator::Calculator::visit(Payoff& p) {
        QL_FAIL("unsupported payoff type: " << p.name());
    }

    void BachelierCalculator::Calculator::visit(PlainVanillaPayoff&) {}

    void BachelierCalculator::Calculator::visit(CashOrNothingPayoff& payoff) {
        bachelier_.alpha_ = bachelier_.DalphaDd_ = 0.0;
        bachelier_.x_ = payoff.cashPayoff();
        bachelier_.DxDstrike_ = 0.0;
        switch (payoff.optionType()) {
            case Option::Call:
                bachelier_.beta_ = bachelier_.cum_d_;
                bachelier_.DbetaDd_ = bachelier_.n_d_;
                break;
            case Option::Put:
                bachelier_.beta_ = 1.0 - bachelier_.cum_d_;
                bachelier_.DbetaDd_ = -bachelier_.n_d_;
                break;
            default:
                QL_FAIL("invalid option type");
        }
    }

    void BachelierCalculator::Calculator::visit(AssetOrNothingPayoff& payoff) {
        bachelier_.beta_ = bachelier_.DbetaDd_ = 0.0;
        switch (payoff.optionType()) {
            case Option::Call:
                bachelier_.alpha_ = bachelier_.cum_d_;
                bachelier_.DalphaDd_ = bachelier_.n_d_;
                break;
            case Option::Put:
                bachelier_.alpha_ = 1.0 - bachelier_.cum_d_;
                bachelier_.DalphaDd_ = -bachelier_.n_d_;
                break;
            default:
                QL_FAIL("invalid option type");
        }
    }

    void BachelierCalculator::Calculator::visit(GapPayoff& payoff) {
        bachelier_.x_ = payoff.secondStrike();
        bachelier_.DxDstrike_ = 0.0;
    }

    Real BachelierCalculator::value() const {
        // forward*alpha + x*beta, written so that for a plain vanilla payoff it
        // reduces to the usual (F-K)*N(d) for calls and (K-F)*N(-d) for puts
        Real result = (forward_ - strike_) * alpha_ + (strike_ * alpha_ + x_ * beta_)
                      + stdDev_ * DalphaDd_;
        return discount_ * result;
    }

    Real BachelierCalculator::delta(Real spot) const {

        // For Bachelier model:
        // Delta = dV/dS = (dV/dF) * (dF/dS)
        // where dF/dS = F/S (assuming forward = spot * exp(r*T))

        Real DforwardDs = forward_ / spot;
        Real deltaFwd = deltaForward();

        return deltaFwd * DforwardDs;
    }

    Real BachelierCalculator::deltaForward() const {
        // dV/dF = discount * (alpha + (K*DalphaDd + x*DbetaDd)/stdDev),
        // since dd/dF = 1/stdDev and d2alpha/dd2 = -d*DalphaDd.
        // At zero volatility the jump term is a Dirac delta at the strike and
        // is left out, as in the other Greeks.

        Real result = alpha_;
        if (stdDev_ > QL_EPSILON)
            result += jump_ / stdDev_;
        return discount_ * result;
    }

    Real BachelierCalculator::elasticity(Real spot) const {
        Real val = value();
        Real del = delta(spot);
        if (val > QL_EPSILON)
            return del / val * spot;
        else if (std::fabs(del) < QL_EPSILON)
            return 0.0;
        else if (del > 0.0)
            return QL_MAX_REAL;
        else
            return QL_MIN_REAL;
    }

    Real BachelierCalculator::elasticityForward() const {
        Real val = value();
        Real del = deltaForward();
        if (val > QL_EPSILON)
            return del / val * forward_;
        else if (std::fabs(del) < QL_EPSILON)
            return 0.0;
        else if (del > 0.0)
            return QL_MAX_REAL;
        else
            return QL_MIN_REAL;
    }

    Real BachelierCalculator::gamma(Real spot) const {

        // For Bachelier model:
        // Gamma = d²V/dS² = d²V/dF² * (dF/dS)²

        Real DforwardDs = forward_ / spot;

        return gammaForward() * DforwardDs * DforwardDs;
    }

    Real BachelierCalculator::gammaForward() const {
        // d²V/dF² = discount * (DalphaDd - d*(K*DalphaDd + x*DbetaDd)/stdDev)/stdDev

        if (stdDev_ <= QL_EPSILON) {
            return 0.0;
        }

        return discount_ * (DalphaDd_ - d_ * jump_ / stdDev_) / stdDev_;
    }

    Real BachelierCalculator::theta(Real spot, Time maturity) const {

        QL_REQUIRE(maturity >= 0.0, "maturity (" << maturity << ") must be non-negative");
        if (close(maturity, 0.0)) return 0.0;
        
        // Theta = -dV/dt = -(r*V - (r-q)*S*Delta + 0.5*σ²*Gamma_F)
        // σ is the normal volatility of the forward, so the diffusion term
        // takes the forward gamma, not the spot one

        return -(std::log(discount_) * value() + std::log(forward_ / spot) * spot * delta(spot) +
                 0.5 * variance_ * gammaForward()) / maturity;
    }

    Real BachelierCalculator::vega(Time maturity) const {
        QL_REQUIRE(maturity >= 0.0, "negative maturity not allowed");

        // For Bachelier model, the value solves the heat equation
        // dV/dstdDev = stdDev * d²V/dF², and stdDev = σ*sqrt(T), so that
        // Vega = dV/dσ = sqrt(T) * discount * (DalphaDd - d*(K*DalphaDd + x*DbetaDd)/stdDev)
        // which is discount * sqrt(T) * n(d) for a plain vanilla payoff

        if (maturity <= QL_EPSILON || stdDev_ <= QL_EPSILON) {
            return 0.0;
        }

        return discount_ * std::sqrt(maturity) * (DalphaDd_ - d_ * jump_ / stdDev_);
    }

    Real BachelierCalculator::rho(Time maturity) const {
        QL_REQUIRE(maturity >= 0.0, "negative maturity not allowed");
        
        // For Bachelier model:
        // Rho = dV/dr = T * (forward * dV/dF - value)
        
        Real deltaFwd = deltaForward();
        Real rho_value = maturity * (deltaFwd * forward_ - value());
        
        return rho_value;
    }

    Real BachelierCalculator::dividendRho(Time maturity) const {
        QL_REQUIRE(maturity >= 0.0, "negative maturity not allowed");
        
        // For Bachelier model:
        // Dividend rho = -T * forward * dV/dF

        return -maturity * deltaForward() * forward_;
    }

    Real BachelierCalculator::strikeSensitivity() const {
        // dV/dK = discount * (DxDstrike*beta - (K*DalphaDd + x*DbetaDd)/stdDev),
        // since dd/dK = -1/stdDev; that is, -N(d) for calls and N(-d) for puts
        // with a plain vanilla payoff. As in deltaForward(), the jump term is
        // left out at zero volatility.

        Real result = DxDstrike_ * beta_;
        if (stdDev_ > QL_EPSILON)
            result -= jump_ / stdDev_;
        return discount_ * result;
    }


    Real BachelierCalculator::strikeGamma() const {
        // d²V/dK² = -discount * (DalphaDd + 2*DxDstrike*DbetaDd
        //                        + d*(K*DalphaDd + x*DbetaDd)/stdDev)/stdDev
        // which is discount * n(d)/stdDev for plain vanilla payoffs

        if (stdDev_ <= QL_EPSILON) {
            return 0.0;
        }

        return -discount_ * (DalphaDd_ + 2.0 * DxDstrike_ * DbetaDd_ + d_ * jump_ / stdDev_)
               / stdDev_;
    }

    // Sensitivity of Vega to forward (Vanna)
    Real BachelierCalculator::vanna(Time maturity) const {
        if (maturity <= QL_EPSILON || stdDev_ <= QL_EPSILON) {
            return 0.0;
        }
        // Vanna = dVega/dF = sqrt(T) * stdDev * d³V/dF³
        //       = sqrt(T) * discount * (-d*DalphaDd + (d²-1)*(K*DalphaDd + x*DbetaDd)/stdDev)/stdDev
        // which is -d/stdDev * Vega for plain vanilla payoffs
        return discount_ * std::sqrt(maturity)
               * (-d_ * DalphaDd_ + (d_ * d_ - 1.0) * jump_ / stdDev_) / stdDev_;
    }

    // Sensitivity of Vega to volatility (Volga)
    Real BachelierCalculator::volga(Time maturity) const {
        if (maturity <= QL_EPSILON || stdDev_ <= QL_EPSILON) {
            return 0.0;
        }
        // Volga = dVega/dσ = T * (d²V/dF² + stdDev² * d⁴V/dF⁴)
        //       = T * discount * (d²*DalphaDd + d*(2-d²)*(K*DalphaDd + x*DbetaDd)/stdDev)/stdDev
        // which is sqrt(T) * d²/stdDev * Vega for plain vanilla payoffs
        return discount_ * maturity
               * (d_ * d_ * DalphaDd_ + d_ * (2.0 - d_ * d_) * jump_ / stdDev_) / stdDev_;
    }
}
