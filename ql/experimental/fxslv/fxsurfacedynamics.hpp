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

/*! \file fxsurfacedynamics.hpp
    \brief How an FX vol surface moves with the forward, and the Bartlett greeks it gives
*/

#ifndef quantlib_fx_surface_dynamics_hpp
#define quantlib_fx_surface_dynamics_hpp

#include <ql/experimental/fxslv/fxpairmarket.hpp>
#include <ql/experimental/fxslv/smilesections/fxsmilesection.hpp>
#include <ql/instruments/payoffs.hpp>
#include <ql/utilities/null.hpp>
#include <string>

namespace QuantLib {

    //! How the vol surface moves with the forward
    /*! Locally, on each expiry's smile: the change of the total vol
        \f$ \rho = \sigma\sqrt{\tau} \f$ at a fixed strike, split into the
        part the forward move \f$ df = dF/F \f$ explains and an
        uncorrelated residual,
        \f[
            d\rho(K) = \alpha(K)\, df + \kappa(K)\, df^2 + \epsilon_b(K),
        \f]
        with \f$ \alpha = E[d\rho \,|\, df] / df \f$ to first order
        (volForwardSensitivity()) and the convexity \f$ \kappa \f$
        (volForwardConvexity(), zero unless a dynamics says otherwise).

        The smile's shape does not fix \f$ \alpha \f$: the same smile 
        is consistent with sticky strike, sticky delta, local vol or a
        stochastic-vol model, so the dynamics is a separate choice. It 
        may be risk neutral (implied by a model's fit, e.g. the cost 
        models' \f$ C_\eta \f$) or historical (a regression of implied
        vol changes on spot returns): a minimum-variance hedge wants the
        latter, a hedge consistent with pricing needs the former.

        Globally, on the whole surface: the market after a spot move
        (marketAfter()), which a spot change of the market applies
        (FxSpotChange).  By default each pillar's smile is moved by the
        local form at the new spot, to second order, and its quotes read
        off it at the new spot in the pair's conventions: a pillar quote
        at \f$ S(1 + x) \f$ moves by the change of that quote of the smile
        \f$ \rho(K) + \alpha(K)\, x + \kappa(K)\, x^2 \f$ from that of
        \f$ \rho(K) \f$ at \f$ S \f$, with \f$ \rho \f$ the surface's
        total vol and \f$ \alpha \f$, \f$ \kappa \f$ those of the
        market's smile section at the pillar.  Only the change is used, as
        the surface need not reproduce the quotes exactly.
        The surface rebuilt from those quotes then moves, at the pillars,
        as the local form says, up to how closely the market's smile model
        fits its quotes; between pillars, as the surface interpolates.
    */
    class FxSurfaceDynamics {
      public:
        virtual ~FxSurfaceDynamics() = default;
        //! A name for reports, e.g. "sticky delta".
        virtual std::string name() const = 0;
        //! \f$ \alpha(K) \f$: total vol per unit \f$ dF/F \f$ at the strike.
        virtual Real volForwardSensitivity(const FxSmileSection& section, Rate strike) const = 0;
        //! \f$ \kappa(K) \f$: total vol per unit \f$ (dF/F)^2 \f$ at the strike; zero by default.
        virtual Real volForwardConvexity(const FxSmileSection&, Rate) const { return 0.0; }
        //! The market after spot moves to \c spot, curves held
        /*! By default the pillars' smiles moved by the local form; the
            quotes of the market returned are then smile strangles.
        */
        virtual FxPairMarket marketAfter(const FxPairMarket& market, Real spot) const;
    };

    //! Vols at fixed strikes do not move with the forward: \f$ \alpha = 0 \f$
    /*! The Bartlett greeks are the same as Black.  Skew stickiness ratio 1. */
    class FxStickyStrikeDynamics : public FxSurfaceDynamics {
      public:
        std::string name() const override { return "sticky strike"; }
        Real volForwardSensitivity(const FxSmileSection&, Rate) const override { return 0.0; }
    };

    //! The smile moves with the forward so vol is fixed in moneyness \f$ K/F \f$
    /*! \f$ \alpha = -\beta \f$, with \f$ \beta = \partial\rho / \partial\ln K \f$
        the slope of the total vol smile.  Fixed in moneyness is fixed in forward 
        delta at a given vol; the smile's own move of the vol is second order.
        Skew stickiness ratio 0.

        With \c convexity also, the second-order term of the exact move in
        moneyness, \f$ \kappa = (\beta + \partial^2\rho / \partial(\ln K)^2) / 2 \f$,
        as in FxCostSmileSectionStickyDeltaConvex; without, \f$ \kappa = 0 \f$,
        as in FxCostSmileSectionStickyDelta.
    */
    class FxStickyDeltaDynamics : public FxSurfaceDynamics {
      public:
        explicit FxStickyDeltaDynamics(bool convexity = false) : convexity_(convexity) {}
        std::string name() const override;
        //! The market convention: the same quotes at the new spot
        /*! The quote conventions depend on the strike only through
            \f$ K/F \f$, and \f$ F \f$ moves with spot, so every smile
            slides in moneyness: to first order (and with \c convexity to
            second) the local form.
        */
        FxPairMarket marketAfter(const FxPairMarket& market, Real spot) const override;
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
        short expiries, in between for stochastic-vol models. The smile
        slides with the forward (sticky delta) and shifts by
        \f$ R\, S_{ATM} \f$ per unit \f$ d\ln F \f$:
        \f[
            \alpha(K) = \sqrt{\tau}\,\left(R\, S(F) - S(K)\right),
        \f]
        with no convexity. One number per expiry, measurable from history
        and comparable across pairs and models
        (see fxSkewStickinessRatio()).
    */
    class FxSkewStickinessDynamics : public FxSurfaceDynamics {
      public:
        explicit FxSkewStickinessDynamics(Real ratio) : ratio_(ratio) {}
        std::string name() const override;
        Real volForwardSensitivity(const FxSmileSection& section, Rate strike) const override;
        Real ratio() const { return ratio_; }

      private:
        Real ratio_;
    };

    //! The dynamics the section's own model implies
    /*! See FxSmileSection::hasImpliedDynamics(): SABR (Bartlett's:
        forward moves at fixed \f$ \alpha \f$ and \f$ \alpha \f$ by
        \f$ \rho\nu \f$ per unit \f$ dF/F \f$) and the cost models
        (\f$ C_\eta / C_\gamma \f$ scaled by \f$ \rho^\alpha \f$; on
        top of the sticky-delta move for the sticky-delta ones, with
        their convexity). \c gammaCost scales the costs to a horizon;
        it is needed only by the sticky-delta cost models with premium-
        adjusted deltas.
    */
    class FxModelImpliedDynamics : public FxSurfaceDynamics {
      public:
        explicit FxModelImpliedDynamics(Real gammaCost = Null<Real>()) : gammaCost_(gammaCost) {}
        std::string name() const override { return "model implied"; }
        Real volForwardSensitivity(const FxSmileSection& section, Rate strike) const override;
        Real volForwardConvexity(const FxSmileSection& section, Rate strike) const override;
        Real gammaCost() const { return gammaCost_; }

      private:
        Real gammaCost_;
    };

    //! Greeks with the forward-driven vol move included in delta and gamma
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

        With FxStickyDeltaDynamics these are the sticky-delta cost
        models' slope greeks (the greeks their costs apply to, with their
        convexity), and with FxModelImpliedDynamics their Bartlett greeks
        (see FxStickyExpectedChanges::unconditional()).
    */
    FxForwardGreeks fxBartlettGreeks(const FxSmileSection& section,
                                     const PlainVanillaPayoff& payoff,
                                     const FxSurfaceDynamics& dynamics,
                                     bool forwardPremium = true,
                                     Real notional = 1.0,
                                     bool notionalInForeignCurrency = true);

    //! The skew stickiness ratio of the dynamics on the section's smile
    /*! \f$ R = 1 + \alpha(F) / (\sqrt{\tau}\, S(F)) \f$ at the forward
        (see FxSkewStickinessDynamics); fails if the smile has no slope at
        the forward, where the ratio is undefined.
    */
    Real fxSkewStickinessRatio(const FxSmileSection& section, const FxSurfaceDynamics& dynamics);

}

#endif
