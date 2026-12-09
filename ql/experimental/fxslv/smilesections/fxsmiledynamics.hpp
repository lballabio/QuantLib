/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Raghav Subbarao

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

/*! \file fxsmiledynamics.hpp
    \brief How an FX smile moves with the forward, and the Bartlett greeks it gives
*/

#ifndef quantlib_fx_smile_dynamics_hpp
#define quantlib_fx_smile_dynamics_hpp

#include <ql/experimental/fxslv/smilesections/fxsmilesection.hpp>
#include <ql/instruments/payoffs.hpp>
#include <ql/utilities/null.hpp>

namespace QuantLib {

    //! How the smile moves with the forward
    /*! The change of the total vol \f$ \rho = \sigma\sqrt{\tau} \f$ at a
        fixed strike over a step, split into the part the forward move
        \f$ df = dF/F \f$ explains and a residual uncorrelated with it,
        \f[
            d\rho(K) = \alpha(K)\, df + \kappa(K)\, df^2 + \epsilon_b(K),
        \f]
        with \f$ \alpha = E[d\rho \,|\, df] / df \f$ to first order
        (volForwardSensitivity()) and the convexity \f$ \kappa \f$
        (volForwardConvexity(), zero unless a dynamics says otherwise).

        The smile's shape does not fix \f$ \alpha \f$: the same smile is
        consistent with sticky strike, sticky delta, local vol or a
        stochastic-vol model, so the dynamics is a separate choice from
        the smile section.  It may be risk neutral (implied by a model's
        fit, e.g. the cost models' \f$ C_\eta \f$) or historical (a
        regression of vol changes on spot returns): a minimum-variance
        hedge wants the latter, a hedge consistent with pricing the former.
    */
    class FxSmileDynamics {
      public:
        virtual ~FxSmileDynamics() = default;
        //! \f$ \alpha(K) \f$: total vol per unit \f$ dF/F \f$ at the strike.
        virtual Real volForwardSensitivity(const FxSmileSection& section, Rate strike) const = 0;
        //! \f$ \kappa(K) \f$: total vol per unit \f$ (dF/F)^2 \f$ at the strike; zero by default.
        virtual Real volForwardConvexity(const FxSmileSection&, Rate) const { return 0.0; }
    };

    //! Vols at fixed strikes do not move with the forward: \f$ \alpha = 0 \f$
    /*! The Bartlett greeks are Black's.  Skew stickiness ratio 1. */
    class FxStickyStrikeDynamics : public FxSmileDynamics {
      public:
        Real volForwardSensitivity(const FxSmileSection&, Rate) const override { return 0.0; }
    };

    //! The smile moves with the forward, fixed in moneyness \f$ K/F \f$
    /*! \f$ \alpha = -\beta \f$, with \f$ \beta = \partial\rho / \partial\ln K \f$
        the slope of the total vol smile: the slope greeks of the
        sticky-delta cost models, for any smile.  Fixed in moneyness is
        fixed in forward delta at a given vol; the smile's own move of the
        vol is second order.  Skew stickiness ratio 0.

        With \c convexity, also the second-order term of the exact move in
        moneyness, \f$ \kappa = (\beta + \partial^2\rho / \partial(\ln K)^2) / 2 \f$,
        as in FxCostSmileSectionStickyDeltaConvex; without, \f$ \kappa = 0 \f$,
        as in FxCostSmileSectionStickyDelta.
    */
    class FxStickyDeltaDynamics : public FxSmileDynamics {
      public:
        explicit FxStickyDeltaDynamics(bool convexity = false) : convexity_(convexity) {}
        Real volForwardSensitivity(const FxSmileSection& section, Rate strike) const override;
        Real volForwardConvexity(const FxSmileSection& section, Rate strike) const override;
        bool convexity() const { return convexity_; }

      private:
        bool convexity_;
    };

    //! The smile moves with a given skew stickiness ratio
    /*! The skew stickiness ratio (Bergomi) is
        \f$ R = (d\sigma_{ATM} / d\ln F) / S_{ATM} \f$, with
        \f$ S = \partial\sigma / \partial\ln K \f$ and the ATM at the forward:
        0 for sticky delta, 1 for sticky strike, about 2 for local vol at
        short expiries, in between for stochastic-vol models.  The smile
        slides with the forward (sticky delta) and shifts by
        \f$ R\, S_{ATM} \f$ per unit \f$ d\ln F \f$:
        \f[
            \alpha(K) = \sqrt{\tau}\,\left(R\, S(F) - S(K)\right),
        \f]
        with no convexity.  One number per expiry, measurable from history
        and comparable across pairs and models
        (see fxSkewStickinessRatio()).
    */
    class FxSkewStickinessDynamics : public FxSmileDynamics {
      public:
        explicit FxSkewStickinessDynamics(Real ratio) : ratio_(ratio) {}
        Real volForwardSensitivity(const FxSmileSection& section, Rate strike) const override;
        Real ratio() const { return ratio_; }

      private:
        Real ratio_;
    };

    //! The dynamics the section's own model implies
    /*! See FxSmileSection::hasImpliedDynamics(): SABR (Bartlett's: the
        forward moves at fixed \f$ \alpha \f$ and \f$ \alpha \f$ by
        \f$ \rho\nu \f$ per unit \f$ dF/F \f$) and the cost models
        (\f$ C_\eta / C_\gamma \f$ scaled by \f$ \rho^\alpha \f$; on top of
        the sticky-delta move for the sticky-delta ones, with their
        convexity).  \c gammaCost scales the costs to a horizon; it is
        needed only by the sticky-delta cost models with premium-adjusted
        deltas.
    */
    class FxModelImpliedDynamics : public FxSmileDynamics {
      public:
        explicit FxModelImpliedDynamics(Real gammaCost = Null<Real>()) : gammaCost_(gammaCost) {}
        Real volForwardSensitivity(const FxSmileSection& section, Rate strike) const override;
        Real volForwardConvexity(const FxSmileSection& section, Rate strike) const override;
        Real gammaCost() const { return gammaCost_; }

      private:
        Real gammaCost_;
    };

    //! Greeks with the forward-correlated vol move in delta and gamma
    /*! Black's greeks at the smile's vol at the strike, with
        \f$ d\rho = \alpha\, df + \kappa\, df^2 + \epsilon_b \f$ substituted
        into \f$ dC = \Delta\, df + \Theta\, d\rho + \Gamma\, df^2
        + \mathrm{Vanna}\, df\, d\rho + \mathrm{Volga}\, d\rho^2 \f$, so that
        they are greeks in \f$ (df, \epsilon_b) \f$:
        \f$ \Delta + \alpha\Theta \f$,
        \f$ \Gamma + \alpha\,\mathrm{Vanna} + \alpha^2\mathrm{Volga} + \kappa\Theta \f$,
        \f$ \mathrm{Vanna} + 2\alpha\,\mathrm{Volga} \f$, theta and volga
        unchanged.  Currencies and premium conventions as
        FxSmileSection::fwdBlackGreeks().

        The sticky-delta cost models' fwdGreeks() are these with
        FxStickyDeltaDynamics (with their convexity) and their Bartlett
        greeks these with FxModelImpliedDynamics.  The flat and scaled
        cost models' fwdGreeks() also regress the forward on the vol,
        which moves theta and volga, and keep Black's vanna; their delta
        and gamma are these with FxModelImpliedDynamics.
    */
    FxForwardGreeks fxBartlettGreeks(const FxSmileSection& section,
                                     const PlainVanillaPayoff& payoff,
                                     const FxSmileDynamics& dynamics,
                                     bool forwardPremium = true,
                                     Real notional = 1.0,
                                     bool notionalInForeignCurrency = true);

    //! The skew stickiness ratio of the dynamics on the section's smile
    /*! \f$ R = 1 + \alpha(F) / (\sqrt{\tau}\, S(F)) \f$ at the forward
        (see FxSkewStickinessDynamics); fails if the smile has no slope at
        the forward, where the ratio is undefined.
    */
    Real fxSkewStickinessRatio(const FxSmileSection& section, const FxSmileDynamics& dynamics);

}

#endif
