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

/*! \file fxmarketchange.hpp
    \brief Named moves of an FX pair's market, by a size: what greeks and P&L explains are along
*/

#ifndef quantlib_fx_market_change_hpp
#define quantlib_fx_market_change_hpp

#include <ql/experimental/fxslv/fxpairmarket.hpp>
#include <ql/experimental/fxslv/fxsurfacedynamics.hpp>
#include <ql/experimental/fxslv/fxvolquotesensitivities.hpp>
#include <string>
#include <vector>

namespace QuantLib {

    //! A named move of a pair's market, by a size in its own units
    /*! Greeks are derivatives of a value along changes, and a P&L
        explain is the same derivatives times the sizes of the changes
        between two markets.  A change can be applied to a market by a
        size (for bumping, and to walk an explain's path) and its size
        measured between two markets (for the explain); applying a size
        and measuring it back gives the size.

        In an explain the changes are applied in order, each measured
        from the market with the earlier ones applied: e.g. a quote
        change after a spot change whose dynamics move the quotes is the
        part of the quotes' move the dynamics did not explain.
    */
    class FxMarketChange {
      public:
        virtual ~FxMarketChange() = default;
        //! For reports, e.g. "spot (sticky delta)", "3M 25RR".
        virtual std::string name() const = 0;
        //! The market moved by \c size.
        virtual FxPairMarket applied(const FxPairMarket& market, Real size) const = 0;
        //! The size of this change from \c from to \c to.
        virtual Real measured(const FxPairMarket& from, const FxPairMarket& to) const = 0;
        //! The finite-difference step.
        virtual Real step() const = 0;
        //! False for a finite move with no derivative (the roll).
        virtual bool isDifferentiable() const { return true; }
    };

    //! Relative spot: \f$ S \to S(1 + h) \f$, the vol quotes move by surface dynamics
    /*! Curves are held constant, so every forward moves by the same
        factor. Measured as \f$ S_{to}/S_{from} - 1 \f$.
    */
    class FxSpotChange : public FxMarketChange {
      public:
        explicit FxSpotChange(ext::shared_ptr<FxSurfaceDynamics> dynamics, Real step = 1.0e-3);
        std::string name() const override;
        FxPairMarket applied(const FxPairMarket& market, Real size) const override;
        Real measured(const FxPairMarket& from, const FxPairMarket& to) const override;
        Real step() const override { return step_; }
        const ext::shared_ptr<FxSurfaceDynamics>& dynamics() const { return dynamics_; }

      private:
        ext::shared_ptr<FxSurfaceDynamics> dynamics_;
        Real step_;
    };

    //! The vol quotes shifted in a direction (FxVolQuoteShift), e.g. the 3M 25RR
    /*! Measured as the least-squares projection of the change of the
        quotes onto the direction, \f$ \langle \Delta q, d \rangle /
        \langle d, d \rangle \f$: for a single quote, its change; for a
        parallel ATM shift, the mean change of the ATMs; for a weighted one,
        mostly that of the short tenors, which move the most.  Quotes with
        broker strangles are compared as smile strangles when the other
        market's are.
    */
    class FxVolQuoteChange : public FxMarketChange {
      public:
        explicit FxVolQuoteChange(FxVolQuoteShift shift, Real step = 1.0e-3);
        std::string name() const override { return shift_.name; }
        FxPairMarket applied(const FxPairMarket& market, Real size) const override;
        Real measured(const FxPairMarket& from, const FxPairMarket& to) const override;
        Real step() const override { return step_; }
        const FxVolQuoteShift& shift() const { return shift_; }

      private:
        FxVolQuoteShift shift_;
        Real step_;
    };

    //! A parallel shift of the continuously compounded zero rates of one curve
    /*! Applied as a zero spread on the curve (ZeroSpreadedTermStructure)
        on its own day counter.  Measured as the mean, over the deliveries
        of the \c from market's pillars, of the change of the zero rate
        from the spot date to the delivery, so a parallel shift is
        measured exactly.
    */
    class FxRateChange : public FxMarketChange {
      public:
        enum Curve { Domestic, Foreign };
        explicit FxRateChange(Curve curve, Real step = 1.0e-4);
        std::string name() const override;
        FxPairMarket applied(const FxPairMarket& market, Real size) const override;
        Real measured(const FxPairMarket& from, const FxPairMarket& to) const override;
        Real step() const override { return step_; }
        Curve curve() const { return curve_; }

      private:
        Curve curve_;
        Real step_;
    };

    //! The roll by business days of the pair's settlement calendar (FxPairMarket::rolled())
    /*! Finite: the size is a whole number of business days, 1 for theta.
        Measured as the business days from one market's date to the
        other's, which must be a business day.
    */
    class FxRollChange : public FxMarketChange {
      public:
        std::string name() const override { return "roll"; }
        FxPairMarket applied(const FxPairMarket& market, Real size) const override;
        Real measured(const FxPairMarket& from, const FxPairMarket& to) const override;
        Real step() const override { return 1.0; }
        bool isDifferentiable() const override { return false; }
    };

    //! The decay: the roll by business days with the variance between fixed dates held
    /*! As FxRollChange, with FxPairMarket::decayed(): the variance left
        to a fixed date falls by that of the time passed, so a long
        option's change of value over it is its time decay, without the
        move of its expiry along the tenors' vols.  Followed by the
        roll-down (FxRollDownChange), the two make the roll.
    */
    class FxDecayChange : public FxMarketChange {
      public:
        std::string name() const override { return "decay"; }
        FxPairMarket applied(const FxPairMarket& market, Real size) const override;
        Real measured(const FxPairMarket& from, const FxPairMarket& to) const override;
        Real step() const override { return 1.0; }
        bool isDifferentiable() const override { return false; }
    };

    //! The roll-down: the vol quotes moved from the decay to the roll of a base market
    /*! The change of the quotes of the base market decayed to a later
        date (FxDecayChange) to those of it rolled there
        (FxPairMarket::rolled()): each tenor's vol is held, so a fixed
        expiry moves along the tenors' vols, and up them when the vols
        per trading time fall with the tenor.  After the decay, the two
        make the roll; with an inverted term structure over holidays,
        the roll-down can outweigh the decay.

        Finite, and relative to the base market, the one the risk engine
        and the explain start from: the size is the business days from
        the base market's date to the market's, so it is measured as the
        days the walk has rolled, and applied to a market on that date
        it gives the market with the base market's rolled quotes, its
        spot and curves kept.  The risk engine checks that its base
        is the engine's market (FxPairMarket::isCopyOf()).
    */
    class FxRollDownChange : public FxMarketChange {
      public:
        explicit FxRollDownChange(FxPairMarket base);
        std::string name() const override { return "roll-down"; }
        FxPairMarket applied(const FxPairMarket& market, Real size) const override;
        Real measured(const FxPairMarket& from, const FxPairMarket& to) const override;
        Real step() const override { return 1.0; }
        bool isDifferentiable() const override { return false; }
        const FxPairMarket& base() const { return base_; }

      private:
        FxPairMarket base_;
    };

    //! The standard changes, in the order of an explain
    /*! The decay and the roll-down (FxDecayChange, FxRollDownChange),
        which make the roll; spot, with the given dynamics; the ATM,
        risk-reversal and butterfly shifts (fxAtmShift(),
        fxRiskReversalShift(), fxButterflyShift()), each with its tenor
        weighting, per move of the 1M by default; and the domestic and
        foreign rates.
    */
    std::vector<ext::shared_ptr<FxMarketChange>>
    fxStandardChanges(const FxPairMarket& market,
                      const ext::shared_ptr<FxSurfaceDynamics>& dynamics,
                      const FxVolQuoteWeightings& weightings = {},
                      Real spotStep = 1.0e-3,
                      Real volStep = 1.0e-3,
                      Real rateStep = 1.0e-4);

    //! As fxStandardChanges(), with one change per vol quote (fxBucketedShifts())
    std::vector<ext::shared_ptr<FxMarketChange>>
    fxBucketedChanges(const FxPairMarket& market,
                      const ext::shared_ptr<FxSurfaceDynamics>& dynamics,
                      Real spotStep = 1.0e-3,
                      Real volStep = 1.0e-3,
                      Real rateStep = 1.0e-4);

}

#endif
