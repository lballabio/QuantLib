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

/*! \file bettersabrfuturesoptionhedge.hpp
    \brief Better-SABR sizing and selection of a futures-and-option hedge
*/

#ifndef quantlib_better_sabr_futures_option_hedge_hpp
#define quantlib_better_sabr_futures_option_hedge_hpp

#include <ql/math/array.hpp>
#include <vector>

namespace QuantLib {

    //! Entry-time decision for the Better-SABR quote-based hedge of one long option.
    class BetterSabrFuturesOptionHedge {
      public:
        //! Uncentred, conditional second moments of the unit cash flows T, U, V.
        /*! T is the long target option, V is one short hedge option, and U is the
            futures cash flow per unit of signed short exposure. Thus the portfolio
            cash flow is T + h U + q V. Include execution costs in those flows.
            Express flows in basis points of the opening forward. Supply moments of
            the scenario cash flows before adding quote forecast uncertainty. The last
            three fields are the two execution-price error variances and their common
            nonnegative covariance estimate. The target is bought and the hedge sold,
            so this common component reduces the target/option cash-flow cross moment.
        */
        struct Moments {
            Real target2, futures2, option2;
            Real targetFutures, targetOption, futuresOption;
            Real targetQuoteVariance, optionQuoteVariance, commonQuoteCovariance;
        };

        struct Candidate {
            Integer futuresDirection; //!< +1 permits short, -1 long, 0 disables futures.
            Real futuresAnchor, optionAnchor; //!< Reference positions for this hedge option.
            Real optionDelta;                 //!< Delta of one long hedge option.
            Real priorRisk;                   //!< Reference hedge RMS error in basis points.
            Array features;                   //!< Predictors in fitted-coefficient order.
            Moments moments;
        };

        struct Result {
            Size optionIndex;  //!< Index in the supplied candidate list.
            Real shortFutures; //!< Normalized short exposure. A negative value denotes a long.
            Real shortOptions; //!< Short hedge-option units per long target unit.
        };

        /*! The fitted coefficients act on each candidate's opening features (base
            predictors followed by entry cost times slope predictors in the published
            rule). riskScale is the target risk in basis points. preferredCandidate
            is the index selected by the reference hedge. Exact ties in the final
            score follow input order.

            Quantities are continuous. Multiply shortFutures by the ratio of the
            target option's point multiplier to the futures multiplier to obtain
            short futures contracts per target contract. Apply the analogous ratio
            to shortOptions if the two options have different multipliers.
        */
        static Result calculate(const std::vector<Candidate>& candidates,
                                Size preferredCandidate,
                                Real riskScale,
                                const Array& futuresCoefficients,
                                const Array& optionCoefficients);
    };

}

#endif
