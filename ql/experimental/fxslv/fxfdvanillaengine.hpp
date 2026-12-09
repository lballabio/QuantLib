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

/*! \file fxfdvanillaengine.hpp
    \brief Finite-difference local-vol engine for FX vanillas, with Dirichlet boundaries
*/

#ifndef quantlib_fx_fd_vanilla_engine_hpp
#define quantlib_fx_fd_vanilla_engine_hpp

#include <ql/instruments/vanillaoption.hpp>
#include <ql/methods/finitedifferences/meshers/fdmmesher.hpp>
#include <ql/processes/blackscholesprocess.hpp>

namespace QuantLib {

    //! Finite-difference Black-Scholes engine for FX vanillas
    /*! Prices a European or American vanilla on the process's local vol
        (or its Black vol, without \c localVol) with the Douglas scheme,
        and reports the solver's delta and gamma at the process's spot,
        from the spline of the solution on the grid.

        It differs from FdBlackScholesVanillaEngine in two ways:

        - the edges of the log-spot grid are Dirichlet boundaries, set to
          the option's value there: zero out of the money, the discounted
          forward intrinsic value in the money (at least the spot intrinsic
          value under early exercise).  QuantLib's operator has zero rows on
          the boundary instead, which in \f$ x = \ln S \f$ leaves an error of
          \f$ \sigma^2 S / 2 \f$ per unit time in the value there; with the
          wing local vols of an FX smile (0.3 to 0.9 against 0.09 at the
          money) that error reaches the centre of the grid and breaks
          put-call parity, by about 9 USD per million on a 3M option,
          whatever the grid.  With these boundaries parity converges at
          second order in the grid.
        - the grid can be given, so that bumped markets reprice on the same
          grid and finite differences of the prices do not take a change of
          grid for a sensitivity; otherwise it is built for each pricing,
          as FdBlackScholesVanillaEngine does (see makeMesher()).

        No dividends, and no overwrite of failed local vols: a local vol
        that fails is an error, not a number to substitute.
    */
    class FxFdBlackScholesVanillaEngine : public VanillaOption::engine {
      public:
        //! A grid of \c xGrid spot points sized for each option priced.
        FxFdBlackScholesVanillaEngine(ext::shared_ptr<GeneralizedBlackScholesProcess> process,
                                      Size tGrid = 100,
                                      Size xGrid = 100,
                                      bool localVol = true);
        //! The given spot grid, for every option priced.
        FxFdBlackScholesVanillaEngine(ext::shared_ptr<GeneralizedBlackScholesProcess> process,
                                      ext::shared_ptr<FdmMesher> mesher,
                                      Size tGrid = 100,
                                      bool localVol = true);

        void calculate() const override;

        //! The log-spot grid FdBlackScholesVanillaEngine would use
        /*! \c xGrid points spanning the process's Black vol to the
            maturity, concentrated around the strike.
        */
        static ext::shared_ptr<FdmMesher>
        makeMesher(const ext::shared_ptr<GeneralizedBlackScholesProcess>& process,
                   Time maturity,
                   Real strike,
                   Size xGrid);

      private:
        ext::shared_ptr<GeneralizedBlackScholesProcess> process_;
        ext::shared_ptr<FdmMesher> mesher_;
        Size tGrid_, xGrid_;
        bool localVol_;
    };

}

#endif
