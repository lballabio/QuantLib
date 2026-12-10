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

/*! \file fxriskengine.hpp
    \brief Greeks of an FX position as derivatives of its value along market changes
*/

#ifndef quantlib_fx_risk_engine_hpp
#define quantlib_fx_risk_engine_hpp

#include <ql/experimental/fxslv/fxmarketchange.hpp>
#include <ql/experimental/fxslv/fxpositionpricer.hpp>
#include <ql/math/array.hpp>
#include <ql/math/matrix.hpp>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace QuantLib {

    //! The evaluation date set to a date for the lifetime of the object, and restored
    /*! A market is built and priced on its own date: a finite change
        such as the roll is priced on the date it moves to.
    */
    class FxEvaluationDateScope {
      public:
        explicit FxEvaluationDateScope(const Date& date);
        ~FxEvaluationDateScope();
        FxEvaluationDateScope(const FxEvaluationDateScope&) = delete;
        FxEvaluationDateScope& operator=(const FxEvaluationDateScope&) = delete;

      private:
        Date saved_;
        bool changed_;
    };

    //! The value of a position in a market, priced on the market's date (FxEvaluationDateScope)
    Real fxValueOn(const FxPositionPricer& pricer, const FxPairMarket& market);

    //! The derivatives of the value of a position along a list of market changes
    /*! Indexed by change, in the order of the risk engine's changes, in
        the changes' own units (FxMarketChange): no scaling.  Reports
        such as fxVanillaGreeks() scale them.
    */
    struct FxSensitivities {
        //! The changes' names.
        std::vector<std::string> names;
        //! The value in the base market.
        Real value;
        //! By change, the derivative of the value by its size
        /*! For a finite change (the roll), the change of the value over
            one step of it.
        */
        Array first;
        //! The second derivatives, along change \f$ i \f$ on markets moved first by \f$ j \f$
        /*! \c second[i][j] is the change of the first derivative along \f$ i \f$
            per unit of \f$ j \f$: \c second[spot][ATM] is how delta
            moves with vol (vanna), \c second[ATM][spot] how vega moves
            with spot.  The two are equal when the changes commute, e.g. a
            spot change that holds the quotes and a quote change; they
            need not otherwise, since a surface dynamics that moves the
            quotes moves the quotes of a vol-shifted market differently.
            In an explain, with \f$ i \f$ applied before \f$ j \f$, the
            cross term is \c second[j][i].

            Null<Real>() where not computed: for a finite change, and for
            the cross terms not asked for.
        */
        Matrix second;
        //! The index of the change of the given name, or Null<Size>() if none.
        Size find(const std::string& name) const;
    };

    //! Derivatives of the value of positions along market changes
    /*! Given a base market and a list of changes (FxMarketChange), the
        value of a position (FxPositionPricer) is a function of the sizes
        of the changes, and its greeks are the derivatives of that
        function at zero: delta is the derivative along a spot change, and
        how the vol quotes move with spot is the spot change's surface
        dynamics; vega along a parallel ATM change; theta is the finite
        change of the roll.

        Two methods:
        - Bumped: central differences of the value over the changed
          markets; a cross term over the markets with one change applied
          and then the other (FxSensitivities::second).
        - Analytic: for a position whose value is a sum of Black values
          (FxPositionPricer::blackTerms()), the chain rule through the
          Black inputs \f$ (\ln F, \rho, \ln B_d) \f$: Black's
          derivatives in them, analytic, and theirs along the changes,
          by central differences of the inputs read off the same changed
          markets, which need no repricing.  The second derivative is
          \f$ J_i^\top \nabla^2 V J_j + \nabla V \cdot H_{ij} \f$, with
          \f$ J \f$ and \f$ H \f$ the inputs' first and second
          derivatives along the changes.
          It agrees with bumping to the order of the steps squared.
        Auto takes the analytic path where it can.

        The changed markets are built once and shared by every position
        priced with the engine, the surface of each built on first use;
        the engine is not thread-safe for that reason.  Its market's date
        must be the evaluation date; a finite change to another date is
        priced on that date.
    */
    class FxRiskEngine {
      public:
        enum Method { Auto, Analytic, Bumped };

        FxRiskEngine(FxPairMarket market,
                     std::vector<ext::shared_ptr<FxMarketChange>> changes,
                     Method method = Auto);

        //! The first derivatives, the second along each change, and the cross terms asked for
        /*! \param crossTerms  ordered pairs of indices of differentiable
                               changes; the pair \f$ (i, j) \f$ fills
                               \c second[i][j] (see FxSensitivities::second).
        */
        FxSensitivities
        sensitivities(const FxPositionPricer& pricer,
                      const std::vector<std::pair<Size, Size>>& crossTerms = {}) const;

        const FxPairMarket& market() const { return market_; }
        const std::vector<ext::shared_ptr<FxMarketChange>>& changes() const { return changes_; }
        std::vector<std::string> names() const;
        Method method() const { return method_; }

      private:
        // the base market with change i applied by si steps, then change j by sj
        const FxPairMarket& changed(Size i, int si, Size j = Null<Size>(), int sj = 0) const;
        // the value of a position after a finite change, priced on the changed market's date
        Real finiteChange(const FxPositionPricer& pricer, Size i, Real value) const;
        void bumped(const FxPositionPricer& pricer,
                    const std::vector<std::pair<Size, Size>>& crossTerms,
                    FxSensitivities& result) const;
        void analytic(const std::vector<FxBlackTerms>& terms,
                      const std::vector<std::pair<Size, Size>>& crossTerms,
                      FxSensitivities& result) const;

        FxPairMarket market_;
        std::vector<ext::shared_ptr<FxMarketChange>> changes_;
        Method method_;
        mutable std::map<std::tuple<Size, int, Size, int>, FxPairMarket> markets_;
    };

}

#endif
