/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Shreehitha Arushan Cheekoti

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

#include <ql/experimental/volatility/ssviblackvolsurface.hpp>
#include <ql/experimental/volatility/svismilesection.hpp>
#include <ql/patterns/visitor.hpp>
#include <cmath>
#include <utility>

namespace QuantLib {

    SsviPowerLawPhi::SsviPowerLawPhi(Real eta, Real gamma)
    : eta_(eta), gamma_(gamma) {
        QL_REQUIRE(eta_ > 0.0, "eta (" << eta_ << ") must be positive");
        QL_REQUIRE(gamma_ > 0.0 && gamma_ <= 0.5,
                   "gamma (" << gamma_ << ") must be in (0, 1/2]");
    }

    Real SsviPowerLawPhi::operator()(Real theta) const {
        QL_REQUIRE(theta > 0.0, "theta (" << theta << ") must be positive");
        return eta_ / (std::pow(theta, gamma_) * std::pow(1.0 + theta, 1.0 - gamma_));
    }

    void SsviPowerLawPhi::checkNoArbitrage(Real rho) const {
        QL_REQUIRE(eta_ * (1.0 + std::fabs(rho)) <= 2.0,
                   "eta(1+|rho|) must be less than or equal to 2 "
                   "for the absence of butterfly arbitrage (eta="
                       << eta_ << ", rho=" << rho << ")");
    }

    SsviHestonLikePhi::SsviHestonLikePhi(Real lambda) : lambda_(lambda) {
        QL_REQUIRE(lambda_ > 0.0, "lambda (" << lambda_ << ") must be positive");
    }

    Real SsviHestonLikePhi::operator()(Real theta) const {
        QL_REQUIRE(theta > 0.0, "theta (" << theta << ") must be positive");
        const Real x = lambda_ * theta;
        // phi = lambda * (x - 1 + exp(-x)) / x^2; the ratio is computed
        // through its Taylor expansion for small x to avoid cancellation
        Real ratio;
        if (x < 1.0e-3)
            ratio = 0.5 - x / 6.0 + x * x / 24.0 - x * x * x / 120.0;
        else
            ratio = (x + std::expm1(-x)) / (x * x);
        return lambda_ * ratio;
    }

    void SsviHestonLikePhi::checkNoArbitrage(Real rho) const {
        QL_REQUIRE(4.0 * lambda_ >= 1.0 + std::fabs(rho),
                   "lambda must be greater than or equal to (1+|rho|)/4 "
                   "for the absence of butterfly arbitrage (lambda="
                       << lambda_ << ", rho=" << rho << ")");
    }


    SsviBlackVolSurface::SsviBlackVolSurface(Handle<Quote> spot,
                                             Handle<YieldTermStructure> dividendTS,
                                             Handle<YieldTermStructure> riskFreeTS,
                                             Handle<BlackVolTermStructure> atmVolatility,
                                             Real rho,
                                             ext::shared_ptr<SsviPhi> phi)
    : spot_(std::move(spot)), dividendTS_(std::move(dividendTS)),
      riskFreeTS_(std::move(riskFreeTS)), atmVolatility_(std::move(atmVolatility)),
      rho_(rho), phi_(std::move(phi)) {
        QL_REQUIRE(std::fabs(rho_) < 1.0, "rho (" << rho_ << ") must be in (-1, 1)");
        QL_REQUIRE(phi_, "null curvature function given");
        phi_->checkNoArbitrage(rho_);

        registerWith(spot_);
        registerWith(dividendTS_);
        registerWith(riskFreeTS_);
        registerWith(atmVolatility_);
    }

    const Date& SsviBlackVolSurface::referenceDate() const {
        return atmVolatility_->referenceDate();
    }

    DayCounter SsviBlackVolSurface::dayCounter() const {
        return atmVolatility_->dayCounter();
    }

    Date SsviBlackVolSurface::maxDate() const {
        return atmVolatility_->maxDate();
    }

    Calendar SsviBlackVolSurface::calendar() const {
        return atmVolatility_->calendar();
    }

    Natural SsviBlackVolSurface::settlementDays() const {
        return atmVolatility_->settlementDays();
    }

    BusinessDayConvention SsviBlackVolSurface::businessDayConvention() const {
        return atmVolatility_->businessDayConvention();
    }

    Real SsviBlackVolSurface::forward(Time t) const {
        return spot_->value() * dividendTS_->discount(t, true) /
               riskFreeTS_->discount(t, true);
    }

    Real SsviBlackVolSurface::theta(Time t) const {
        return atmVolatility_->blackVariance(t, forward(t), true);
    }

    std::vector<Real> SsviBlackVolSurface::sviParameters(Time t) const {
        QL_REQUIRE(t > 0.0, "SSVI slice requires a positive time (" << t << " given)");
        const Real th = theta(t);
        QL_REQUIRE(th > 0.0, "SSVI slice requires a positive ATM total variance ("
                                 << th << " given at t=" << t << ")");
        const Real ph = (*phi_)(th);
        const Real sqrtOneMinusRho2 = std::sqrt(1.0 - rho_ * rho_);
        // order expected by SviSmileSection: a, b, sigma, rho, m
        return {0.5 * th * (1.0 - rho_ * rho_), 0.5 * th * ph, sqrtOneMinusRho2 / ph, rho_,
                -rho_ / ph};
    }

    Real SsviBlackVolSurface::blackVarianceImpl(Time t, Real strike) const {
        const Real th = theta(t);
        if (th <= 0.0)
            return 0.0;
        const Real ph = (*phi_)(th);
        const Real k = std::log(std::max(strike, QL_MIN_POSITIVE_REAL) / forward(t));
        const Real z = ph * k + rho_;
        return 0.5 * th * (1.0 + rho_ * ph * k + std::sqrt(z * z + 1.0 - rho_ * rho_));
    }

    ext::shared_ptr<SmileSection> SsviBlackVolSurface::smileSectionImpl(Time t) const {
        return ext::make_shared<SviSmileSection>(t, forward(t), sviParameters(t));
    }

    void SsviBlackVolSurface::accept(AcyclicVisitor& v) {
        auto* v1 = dynamic_cast<Visitor<SsviBlackVolSurface>*>(&v);
        if (v1 != nullptr)
            v1->visit(*this);
        else
            BlackVarianceTermStructure::accept(v);
    }

}
