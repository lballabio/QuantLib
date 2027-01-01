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

/*! \file fxpnlexplain.hpp
    \brief P&L explain of an FX position along market changes.
*/

#ifndef quantlib_fx_pnl_explain_hpp
#define quantlib_fx_pnl_explain_hpp

#include <ql/experimental/fxslv/fxpairmarket.hpp>
#include <ql/experimental/fxslv/fxriskengine.hpp>
#include <string>
#include <utility>
#include <vector>

namespace QuantLib {

    //! A P&L explain along market changes: the change of value split by change
    /*! The changes of a risk engine (FxRiskEngine), in its order, walk
        from its market to the next one: each change's size is measured
        from the market with the earlier changes applied
        (FxMarketChange::measured()), and applied to it.  So a spot
        change applied with a surface dynamics moves the vol quotes as
        the dynamics expect, and the vol quote changes after it are only
        the part of the quotes' move the dynamics did not explain.  With
        fxStandardChanges(): the decay and roll-down, spot, the ATM, risk-reversal and
        butterfly shifts, the domestic and foreign rates.

        The P&L of each change is the Taylor expansion of the value with
        the engine's derivatives, all taken at its market:
        - first order, \f$ \partial V/\partial h_i\, h_i \f$; for a finite
          change (the decay, the roll-down), the change of the value over it, priced on
          the date it moves to;
        - second order, \f$ \frac{1}{2}\,\partial^2 V/\partial h_i^2\, h_i^2 \f$;
        - cross terms, for the pairs asked for, of change \f$ i \f$
          applied before \f$ j \f$: \f$ \partial^2 V/\partial h_j\,
          \partial h_i\; h_i h_j \f$, the derivative along the later change
          on markets moved by the earlier one (FxSensitivities::second):
          for spot and then the ATM vol, the change of vega with spot,
          navva, not vanna.

        The residual, the change of value not explained, splits in two:
        the expansion's own error (third order; the change of the
        derivatives over the roll, such as charm and the vol roll-down,
        since they are taken at today's market), up to the market at the
        end of the walk; and the moves the changes do not span, from the
        end of the walk to the next market (a move of the ATMs
        other than by the weights of the ATM change, a change of the shape of a
        curve, an event).  A dynamics that moves the quotes moves each
        pillar and delta by its own amount, so the rest of the quotes'
        move is not in those weights even when the market's is: use one change
        per quote (fxBucketedChanges()) to span it.

        Values in domestic currency, each on its own date.
    */
    struct FxPnlExplain {
        //! The changes' names.
        std::vector<std::string> names;
        //! The value in the engine's market, at the end of the walk, and in the next market.
        Real startValue, pathEndValue, endValue;
        //! The size of each change, measured along the walk.
        Array sizes;
        //! By change: the first-order P&L, or for a finite change its P&L.
        Array firstOrder;
        //! By change: the second-order P&L; zero for a finite change.
        Array secondOrder;
        //! \c cross[i][j], \f$ i < j \f$: the cross term of change \f$ i \f$ before \f$ j \f$
        /*! Zero for the pairs not asked for, and below the diagonal. */
        Matrix cross;

        Real total() const { return endValue - startValue; }
        Real explained() const;
        Real residual() const { return total() - explained(); }
        //! The expansion's error: the change of value to the end of the walk not explained.
        Real expansionResidual() const { return pathEndValue - startValue - explained(); }
        //! The moves the changes do not span: from the end of the walk to the next market.
        Real unspannedResidual() const { return endValue - pathEndValue; }
    };

    //! The P&L explain of a position from the engine's market to the next one
    /*! \param engine      its market is today's, its changes the explain's,
                           in order; the evaluation date must be its date.
        \param pricer      the position.
        \param next        the next market: same pair, tenors and deltas,
                           on the same or a later date.
        \param crossTerms  pairs of differentiable changes, either way
                           round, whose cross terms to include;
                           fxSpotCrossTerms() by default.
    */
    FxPnlExplain fxPnlExplain(const FxRiskEngine& engine,
                              const FxPositionPricer& pricer,
                              const FxPairMarket& next,
                              const std::vector<std::pair<Size, Size>>& crossTerms);
    //! As above, with the cross terms of spot with every other differentiable change
    FxPnlExplain fxPnlExplain(const FxRiskEngine& engine,
                              const FxPositionPricer& pricer,
                              const FxPairMarket& next);

    //! Spot (the change whose name starts with "spot") with every other differentiable change
    std::vector<std::pair<Size, Size>> fxSpotCrossTerms(const FxRiskEngine& engine);

    //! The explain with the lines of each kind of vol quote summed, for display
    /*! The lines of one change per quote (fxBucketedChanges()), named
        "<tenor> ATM", "<tenor> <delta>RR" and "<tenor> <delta>BF", are
        summed into one line each, "ATM", "risk reversals" and
        "butterflies", in the place of the first line of the kind; the
        other lines are kept as they are.  A summed line's size is
        Null<Real>(), since sizes of different quotes do not add; the
        cross terms between two lines of the same kind join its second
        order, as those of a single change made of them would, and those
        between kinds are summed.  The explained P&L, and the residuals,
        are unchanged.
    */
    FxPnlExplain fxPnlExplainByKind(const FxPnlExplain& explain);

}

#endif
