/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Abdelmalik Berrada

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

/*! \file stratifiedgarchengine.hpp
    \brief Stratified Sobol pricing of European options under two-component GARCH
*/

#ifndef quantlib_stratified_garch_engine_hpp
#define quantlib_stratified_garch_engine_hpp

#include <ql/handle.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <ql/quote.hpp>
#include <ql/termstructures/yieldtermstructure.hpp>
#include <ql/time/calendar.hpp>
#include <cstdint>
#include <vector>

namespace QuantLib {

    //! European call and put engine for a two-component GARCH model.
    /*! The forward quote must match the exercise date. Each business day
        after the discount curve's reference date up to and including expiry
        is one model step. Supply both initial variances in per-step units.

        The two variance components share the same return shock. With
        \f$h=(1-w)h_f+w h_s\f$, the log forward increment is
        \f$R=vY-\log E[\exp(vY)]\f$, where \f$v^2=h\exp(L+a)\f$ and
        \f$Y\f$ is the standardized normal mixture below. The premium state
        evolves as \f$a'=\phi a+\sigma U\f$ with an independent normal shock.

        Define \f$z=(R-(\lambda-1/2)h)/\sqrt{h}\f$. For each component
        \f$x\in\{h_f,h_s\}\f$ with target persistence \f$\rho_x\f$, set
        \f$q_x=(1-\rho_x)/(1-\beta-\alpha\gamma^2)\f$ and update
        \f[
            x' = q_x\left[\omega+\alpha(z-\gamma\sqrt{x})^2\right]
                 + [1-q_x(1-\beta)]x.
        \f]

        By default the engine stratifies up to four stress indicators
        before expiry, uses a linearly scrambled Sobol net per stratum
        and integrates the last return analytically. Matching the weighted
        mean of the simulated forwards to the quote preserves put-call
        parity on the finite grid. Use ForwardAdjustment::Unadjusted to study
        the unadjusted quadrature error. In that case parity holds only
        up to the numerical error in the first moment.

        The seed is deterministic, including zero. The total path count
        must be a power of two with at least one path per stratum.
        A single session requires no simulation.

        Reference: A. Berrada, Stratified Sobol integration for short-dated
        GARCH option pricing (2026), https://zenodo.org/records/25262546.

        \ingroup vanillaengines
    */
    class StratifiedGarchEngine : public VanillaOption::engine {
      public:
        //! Antithetic pairs reverse both Gaussian shocks and keep the stress events.
        enum class Sampling { Stratified, StratifiedAntithetic, Sobol, SobolAntithetic };
        enum class ForwardAdjustment { MatchMean, Unadjusted };

        //! The slow weight w and persistence targets refer to the physical dynamics.
        struct Variance {
            Handle<Quote> fast, slow;
            Real omega, alpha, beta, gamma, lambda;
            Real fastPersistence, slowPersistence, slowWeight;
        };

        //! The current state a, log level L, persistence and shock size.
        struct Premium {
            Handle<Quote> state;
            Real level, persistence, sigma;
        };

        //! With probability p draw N(-shift, scale^2), otherwise N(0,1), then standardize.
        struct Stress {
            Real probability, shift, scale;
        };

        StratifiedGarchEngine(Handle<Quote> forward,
                              Handle<YieldTermStructure> discountCurve,
                              Calendar calendar,
                              Variance variance,
                              Premium premium,
                              Stress stress,
                              Size samples = 4096,
                              std::uint32_t seed = 42,
                              Sampling sampling = Sampling::Stratified,
                              ForwardAdjustment adjustment = ForwardAdjustment::MatchMean);

        void calculate() const override;

        //! Discounted prices in input order, sharing a single simulation across strikes.
        std::vector<Real>
        prices(Option::Type type, const Date& expiry, const std::vector<Real>& strikes) const;

      private:
        Handle<Quote> forward_;
        Handle<YieldTermStructure> discountCurve_;
        Calendar calendar_;
        Variance variance_;
        Premium premium_;
        Stress stress_;
        Size samples_;
        std::uint32_t seed_;
        Sampling sampling_;
        ForwardAdjustment adjustment_;
    };

}

#endif
