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

/*! \file fxgreekmodel.hpp
    \brief How the smile moves with spot, for the spot greeks of an FX vanilla
*/

#ifndef quantlib_fx_greek_model_hpp
#define quantlib_fx_greek_model_hpp

#include <ql/experimental/fxslv/fxpairmarket.hpp>
#include <ql/experimental/fxslv/smilesections/fxsmiledynamics.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <ql/methods/finitedifferences/meshers/fdmmesher.hpp>
#include <ql/processes/blackscholesprocess.hpp>
#include <ql/termstructures/volatility/equityfx/fixedlocalvolsurface.hpp>
#include <iosfwd>
#include <string>
#include <utility>
#include <vector>

namespace QuantLib {

    //! Prices an FX vanilla position on a pair's market and on markets bumped from it
    /*! What a greek model (FxGreekModel) needs to reprice the position:
        the option, today's market, the notional, and the finite-difference
        grid that every bump of the market is priced on, so that the bumps
        do not move the grid.  A European option is priced with Black at the
        smile's vol; one with early exercise with local vol on that grid.

        Values, deltas and gammas are for the notional, in domestic
        currency per unit of spot as appropriate (see FxVanillaGreeks).
    */
    class FxVanillaRepricer {
      public:
        //! value, delta and gamma (in spot) of the position, for the notional
        struct Valuation {
            Real value, delta, gamma;
        };

        /*! \param option            the option to price; it is given pricing
                                     engines as it is repriced.
            \param market            today's market.
            \param notional          the notional in foreign currency.
            \param tGrid             finite-difference time steps.
            \param xGrid             finite-difference spot grid points.
            \param localVolFallback  the vol used where Dupire local vol is not
                                     defined; none by default.
        */
        FxVanillaRepricer(ext::shared_ptr<VanillaOption> option,
                          FxPairMarket market,
                          Real notional = 1.0e6,
                          Size tGrid = 100,
                          Size xGrid = 100,
                          Volatility localVolFallback = Null<Volatility>());

        const FxPairMarket& market() const { return market_; }
        const ext::shared_ptr<VanillaOption>& option() const { return option_; }
        Real strike() const { return strike_; }
        Date expiry() const;
        Real notional() const { return notional_; }
        Volatility localVolFallback() const { return localVolFallback_; }
        //! Whether the option can be exercised before its expiry.
        bool earlyExercise() const;

        //! The finite-difference grid of today's market, for every bump of it
        const ext::shared_ptr<FdmMesher>& mesher() const;
        //! A finite-difference grid for the option in another market
        ext::shared_ptr<FdmMesher>
        makeMesher(const ext::shared_ptr<GeneralizedBlackScholesProcess>& process) const;

        //! With the given process: analytic Black, or local vol on the given grid
        /*! With a grid, delta and gamma are the solver's, read from its
            solution at the process's spot.
        */
        Valuation valuation(const ext::shared_ptr<GeneralizedBlackScholesProcess>& process,
                            const ext::shared_ptr<FdmMesher>& mesher = nullptr) const;
        //! ...of another option, on the same terms
        Valuation valuation(VanillaOption& option,
                            const ext::shared_ptr<GeneralizedBlackScholesProcess>& process,
                            const ext::shared_ptr<FdmMesher>& mesher = nullptr) const;
        //! With Black at a constant vol (per year of the market's trading time) and spot
        Valuation blackValuation(const FxPairMarket& market, Volatility vol, Real spot) const;

        //! Value in a market: Black on the smile, or local vol on today's grid
        Real value(const FxPairMarket& market) const;
        //! Value in today's market, computed once
        Real value() const;

        //! The market with its ATM quotes shifted in parallel
        static FxPairMarket withAtmsShifted(const FxPairMarket& market, Real shift);

      private:
        ext::shared_ptr<VanillaOption> option_;
        FxPairMarket market_;
        Real notional_;
        Size tGrid_, xGrid_;
        Volatility localVolFallback_;
        Real strike_;
        mutable ext::shared_ptr<FdmMesher> mesher_;
        mutable Real value_ = Null<Real>();
    };

    //! The spot derivatives of the value of a position: dV/dS, d2V/dS2, d2V/(dS dvol)
    /*! For the notional; the vol is the parallel ATM vol, as in
        FxVanillaBumpRisk.
    */
    struct FxSpotGreeks {
        Real delta, gamma, vanna;
    };

    //! How the smile moves with spot, for the spot greeks of FxVanillaBumpRisk
    /*! The greeks that hold spot fixed (value, vega, volga, theta, rega,
        sega) are the same in every model; delta, gamma and vanna are those
        of the model's dynamics, and vanna is in every model the change of
        its delta with a parallel shift of the ATM quotes.

        A model is an object, so that it can carry state: a calibration, a
        historical skew stickiness ratio, a local vol grid.  The models
        are:
        - FxStickyStrikeGreekModel: implied vols at fixed strikes held.
        - FxStickyDeltaGreekModel: the surface rebuilt from the same quotes
          at the bumped spot (market convention).
        - FxFrozenLocalVolGreekModel: local vol held at each (t, K).
        - FxSurfaceDynamicsGreekModel: the move of the vol at the strike that
          an FxSurfaceDynamics gives, e.g. the Bartlett dynamics of the
          market's SABR or cost-model smile (FxModelImpliedDynamics), or a
          skew stickiness ratio (FxSkewStickinessDynamics).

        Type names the common ones, for code that chooses a model at run
        time (makeFxGreekModel()).
    */
    class FxGreekModel {
      public:
        //! The common models, as built by makeFxGreekModel()
        enum Type {
            //! FxStickyStrikeGreekModel
            StickyStrike,
            //! FxStickyDeltaGreekModel
            StickyDelta,
            //! FxFrozenLocalVolGreekModel with its default grid
            FrozenLocalVol,
            //! FxSurfaceDynamicsGreekModel with FxModelImpliedDynamics
            Bartlett
        };

        virtual ~FxGreekModel() = default;
        //! A name for reports, e.g. "sticky delta".
        virtual std::string name() const = 0;
        //! Whether the model handles options with early exercise.
        virtual bool handlesEarlyExercise() const { return false; }
        //! Delta, gamma and vanna of the position in the repricer's market
        /*! \param spotBump  relative spot bump, for models that bump spot.
            \param volBump   absolute parallel ATM vol bump, for vanna.
        */
        virtual FxSpotGreeks
        spotGreeks(const FxVanillaRepricer& pricer, Real spotBump, Real volBump) const = 0;
    };

    std::ostream& operator<<(std::ostream& out, FxGreekModel::Type type);
    std::ostream& operator<<(std::ostream& out, const FxGreekModel& model);

    //! One of the common models, with its default settings
    ext::shared_ptr<FxGreekModel> makeFxGreekModel(FxGreekModel::Type type);

    //! Implied vols at fixed strikes held: Black at the option's vol
    /*! Analytic delta and gamma; vanna from the change of that delta with
        vol.  European options only: with early exercise there is no single
        implied vol to hold.
    */
    class FxStickyStrikeGreekModel : public FxGreekModel {
      public:
        std::string name() const override { return "sticky strike"; }
        FxSpotGreeks
        spotGreeks(const FxVanillaRepricer& pricer, Real spotBump, Real volBump) const override;
    };

    //! The surface rebuilt from the same quotes at the bumped spot
    /*! The market convention: the smile re-anchors in delta at the bumped
        spot.  Central differences over the markets rebuilt at the bumped
        spots.  The quote conventions are invariant to scaling spot and
        strikes together, so a vanilla's price is homogeneous of degree one
        in them, and \f$ S^2\,\partial^2V/\partial S^2 = K^2\,\partial^2V/
        \partial K^2 \f$, the density the smile implies at the strike.  With
        early exercise, the markets are priced with local vol on today's
        grid.

        Unlike FxStickyDeltaDynamics, which moves the vol at the strike by
        the first-order slide of one smile section, this rebuilds the whole
        surface, with the quotes' own delta conventions.
    */
    class FxStickyDeltaGreekModel : public FxGreekModel {
      public:
        std::string name() const override { return "sticky delta"; }
        bool handlesEarlyExercise() const override { return true; }
        FxSpotGreeks
        spotGreeks(const FxVanillaRepricer& pricer, Real spotBump, Real volBump) const override;
    };

    //! Local vol held at each (t, K): the local-vol model's own dynamics
    /*! Dupire local vol is sampled on a (t, K) grid at today's spot and
        held as spot moves; delta and gamma are the finite-difference
        solver's, read from its solution at today's spot, and vanna the
        change of that delta with vol, the local vol of each vol-shifted
        surface frozen on the same grid.  The spot bump is not used.

        Implied vols at a fixed strike then move with spot by about the
        skew \f$ \partial\sigma/\partial K \f$, the opposite of sticky
        delta's \f$ -\partial\sigma/\partial K \f$ (Hagan et al., 2002):
        with a put skew, a call's delta is below its sticky-strike delta,
        and its sticky-delta one above.  The gamma includes the convexity
        of the short-dated local vols in the strike, which comes from how
        the surface is interpolated in time before its first pillar.
    */
    class FxFrozenLocalVolGreekModel : public FxGreekModel {
      public:
        /*! \param timePoints    evenly spaced time points in the grid; a
                                 point either side of each pillar is added,
                                 where local vol steps.
            \param strikePoints  strike points in the grid.
            \param strikeSpread  half-width of the strike grid in units of
                                 \f$ \sigma_{ATM}\sqrt{T} \f$.
        */
        explicit FxFrozenLocalVolGreekModel(Size timePoints = 25,
                                            Size strikePoints = 50,
                                            Real strikeSpread = 3.5);
        std::string name() const override { return "frozen local vol"; }
        bool handlesEarlyExercise() const override { return true; }
        FxSpotGreeks
        spotGreeks(const FxVanillaRepricer& pricer, Real spotBump, Real volBump) const override;

        //! The (t, K) grid the local vol is frozen on for the repricer's option
        std::pair<std::vector<Time>, std::vector<Real>> grid(const FxVanillaRepricer& pricer) const;
        //! The market's local vol, frozen on the grid
        static ext::shared_ptr<FixedLocalVolSurface>
        frozenLocalVol(const FxPairMarket& market,
                       const std::vector<Time>& times,
                       const std::vector<Real>& strikes,
                       Volatility localVolFallback = Null<Volatility>());

      private:
        Size timePoints_, strikePoints_;
        Real strikeSpread_;
    };

    //! The vol at the strike moved with spot by a smile dynamics
    /*! Black at the surface's vol at the strike, the total vol
        \f$ \rho = \sigma\sqrt{\tau} \f$ moved by
        \f$ \alpha(K)\,x + \kappa(K)\,x^2 \f$ at the spot \f$ S(1 + x) \f$,
        with \f$ \alpha \f$ and \f$ \kappa \f$ those of the dynamics
        (FxSurfaceDynamics) on a smile section of the market's model at the
        option's expiry (FxPairMarket::smileSection()); at fixed rates
        \f$ dF/F = dS/S \f$.  Delta and gamma are central differences in
        spot; to that order they are the Bartlett greeks (fxBartlettGreeks())
        in spot rather than the forward.  Vanna is the change of the delta
        with vol, the section refitted to each vol-shifted market.

        With FxModelImpliedDynamics, these are Bartlett's greeks for a SABR
        smile and the cost models' own dynamics for theirs; with
        FxStickyStrikeDynamics, sticky strike's; with
        FxSkewStickinessDynamics, those of a given (e.g. historical) skew
        stickiness ratio.  European options only.
    */
    class FxSurfaceDynamicsGreekModel : public FxGreekModel {
      public:
        explicit FxSurfaceDynamicsGreekModel(ext::shared_ptr<FxSurfaceDynamics> dynamics);
        std::string name() const override { return name_; }
        FxSpotGreeks
        spotGreeks(const FxVanillaRepricer& pricer, Real spotBump, Real volBump) const override;
        const ext::shared_ptr<FxSurfaceDynamics>& dynamics() const { return dynamics_; }

      private:
        ext::shared_ptr<FxSurfaceDynamics> dynamics_;
        std::string name_;
    };

}

#endif
