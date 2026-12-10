/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2025 Raghav Subbarao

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

/*! \file fxcostsmilesection.hpp
    \brief FX cost-model smile sections (flat, scaled, and general-alpha dynamics).
*/

#ifndef quantlib_cost_fx_smile_section_hpp
#define quantlib_cost_fx_smile_section_hpp

#include <ql/math/array.hpp>
#include <ql/math/polynomialmathfunction.hpp>
#include <ql/math/quadratic.hpp>
#include <ql/experimental/fxslv/smilesections/fxsmilesectionbystrike.hpp>
#include <ql/experimental/fxslv/smilesections/fxstickydeltasolver.hpp>
#include <functional>

namespace QuantLib {

    //! Cubic polynomial with its real roots
    /*! Coefficients are given in increasing powers. */
    class CubicPolynomial : public PolynomialFunction {
      public:
        explicit CubicPolynomial(const std::vector<Real>& coeff) : PolynomialFunction(coeff) {
            QL_REQUIRE(coeff.size() == 4, "cubic requires four coefficients to initialize");
        }

        //! Replaces \c zeros with the real roots, ascending, and returns their number.
        /*! A repeated root is given once. */
        Integer roots(std::vector<Real>& zeros);
    };

    //! Quartic polynomial with its real roots
    /*! Coefficients are given in increasing powers. */
    class QuarticPolynomial : public PolynomialFunction {
      public:
        explicit QuarticPolynomial(const std::vector<Real>& coeff) : PolynomialFunction(coeff) {
            QL_REQUIRE(coeff.size() == 5, "quartic requires five coefficients to initialize");
        }

        //! Replaces \c zeros with the real roots, ascending, and returns their number.
        /*! A repeated root is given once. */
        Integer roots(std::vector<Real>& zeros);
    };

    /*! Base class for FX cost-model smile sections.

        Calibrates the four cost parameters [Cgamma, Ctheta, Ceta, Comega] via
        weighted SVD regression on the quoted market smile, for a general power-law
        dynamics exponent alpha in [0,1]:

            d(rho) = c * rho^alpha

        The default volByStrikeImpl() solves the cost equation by Newton-Raphson.
        Derived classes may override volByStrikeImpl() with closed-form solvers when
        alpha takes a special value (0 → quartic, 1 → biquadratic/quadratic).
    */
    class FxCostSmileSection : public FxSmileSectionByStrike {
      public:
        //! Date mode (see FxSmileSection).
        FxCostSmileSection(const Date& exerciseDate,
                           const Handle<Quote>& spot,
                           const ext::shared_ptr<FxSmileQuotes>& quotes,
                           const Handle<YieldTermStructure>& foreignDiscount,
                           const Handle<YieldTermStructure>& domesticDiscount,
                           DeltaVolQuote::DeltaType deltaType,
                           DeltaVolQuote::AtmType atmType,
                           Real alpha,
                           const DayCounter& dayCounter,
                           const FxSettleConvention& settlement,
                           const Date& referenceDate = Date(),
                           bool weightedCalibrationFlag = true);

        //! Time mode (see FxSmileSection).
        FxCostSmileSection(Time exerciseTime,
                           const Handle<Quote>& spot,
                           const ext::shared_ptr<FxSmileQuotes>& quotes,
                           const Handle<YieldTermStructure>& foreignDiscount,
                           const Handle<YieldTermStructure>& domesticDiscount,
                           DeltaVolQuote::DeltaType deltaType,
                           DeltaVolQuote::AtmType atmType,
                           Real alpha = 0.5,
                           const DayCounter& dayCounter = DayCounter(),
                           bool weightedCalibrationFlag = true);

        bool weightedCalibration() const { return weightedCalibrationFlag_; }
        Real alpha() const { return alpha_; }
        //! Fitted costs \f$ [C_\gamma, C_\theta, C_\eta, C_\omega] \f$, normalised to \f$ C_\gamma = 1 \f$.
        const std::vector<Real>& costs() const { calculate(); return params_; }
        //! The costs scaled to a horizon: \f$ C_\gamma \f$ = \c gammaCost
        /*! The calibration fixes only the ratios of the costs; their scale
            is that of the horizon, \f$ C_\gamma = E[(dF/F)^2] \f$ over it
            (e.g. \f$ \sigma^2 / 365 \f$ for a day).
        */
        std::vector<Real> costs(Real gammaCost) const;

        //! Greeks with the regression of each driver on the other
        /*! With \f$ \rho \f$ the total vol at the strike, the model's
            moves give \f$ E[d\rho\,|\,df] = \rho^\alpha (C_\eta / C_\gamma)\, df \f$
            and \f$ E[df\,|\,d\rho] = C_\eta / (C_\omega \rho^\alpha)\, d\rho \f$;
            delta and gamma absorb the first, theta and volga the second,
            and vanna is Black's.  With \f$ \alpha = 0 \f$ and 1 these are
            the flat and scaled dynamics' greeks.
            The joint df * drho terms are included twice - once for spot 
            dependence and once for vol dependence. So these greeks cannot
            be used for pnl brakdowns.
        */
        FxForwardGreeks fwdGreeks(const PlainVanillaPayoff& payoff,
                                  bool forwardPremium = true,
                                  Real notional = 1.0,
                                  bool notionalInForeignCurrency = true) const override;

        //! Expected P&L of each greek: the costs times their greeks
        /*! \f$ [C_\gamma (\Gamma + s \Delta),\; C_\theta \rho^\alpha \Theta,\;
            C_\eta \rho^\alpha \mathrm{Vanna},\; C_\omega \rho^{2\alpha} \mathrm{Volga}] \f$,
            in the order of costs(), with \f$ s = 1 \f$ for premium-adjusted
            deltas (the drift of the forward in the foreign numeraire) and 0
            otherwise.  The greeks are Black's here and the slope greeks in
            the sticky-delta models; the smile solves the cost equation, so
            the four sum to zero.  The costs are those scaled to
            \c gammaCost if given, else as fitted (\f$ C_\gamma = 1 \f$).
        */
        std::vector<Real> dollarCosts(const PlainVanillaPayoff& payoff,
                                      bool forwardPremium = true,
                                      Real notional = 1.0,
                                      bool notionalInForeignCurrency = true,
                                      Real gammaCost = Null<Real>()) const;
        //! Dollar costs of a call at the strike.
        std::vector<Real> dollarCosts(Real strike,
                                      bool forwardPremium = true,
                                      Real notional = 1.0,
                                      bool notionalInForeignCurrency = true,
                                      Real gammaCost = Null<Real>()) const;

        //! Regression of the total vol shock on the forward move
        /*! With dynamics \f$ \Delta\rho = \rho^\alpha \Delta\tilde\rho \f$ the
            costs give \f$ E[\Delta\tilde\rho \,|\, dF/F] = (C_\eta / C_\gamma)\, dF/F \f$,
            so the ATM vol moves by
            \f$ (C_\eta / C_\gamma)\, \rho_{ATM}^\alpha / \sqrt{\tau} \f$
            per unit \f$ dF/F \f$.  With flat dynamics the move is parallel 
            in total vol, i.e. an ATM move with unchanged risk reversals and
            butterflies.
        */
        Real atmVolForwardSensitivity() const override;
        //! \f$ \rho(K)^\alpha\, C_\eta / C_\gamma \f$: the regression of the vol on the forward.
        bool hasImpliedDynamics() const override { return true; }
        Real impliedVolForwardSensitivity(Rate strike, Real gammaCost) const override;

        //! Half-width of the solved smile in log-moneyness, in reference total vols.
        /*! Beyond it (about \f$ |d_\pm| > 8 \f$) the total variance is
            extrapolated linearly, so that local vol stays finite in the far
            wings, where the cost equation's own wings may approach Lee's
            moment bound (the scaled dynamics' total variance tends to
            \f$ 2|x| \f$, where the density vanishes).
        */
        static constexpr Real smileRange = 8.0;

      private:
        //! \name FxSmileSection interface
        //@{
        virtual void calibrate() const override;
        //@}

        //! \name FxSmileSectionByStrike interface
        //@{
        Volatility volByStrikeImpl(Real strike,
                                   Real fwd,
                                   Time tau,
                                   const std::vector<Real>& params) const override;
        //@}

        bool weightedCalibrationFlag_;
        Real alpha_;

      protected:
        //! Half-width in log-moneyness of the solved smile for an expiry time.
        Real solvedRange(Time tau) const;
        //! Total variance with linear wings beyond solvedRange()
        /*! \c variance gives the total variance at a log-moneyness
            \f$ x = \ln(F/K) \f$ within the range.  Beyond it the total
            variance is extrapolated linearly from the end of the range, with
            the slope there capped at 1.9 in absolute value, inside Lee's
            moment bound of 2, so that the density stays positive.
        */
        Real wingTotalVariance(Real x,
                               Time tau,
                               const std::function<Real(Real)>& variance) const;
        Array initialParams() const override;
        //! The target's weight if the calibration is weighted, 1 otherwise.
        Real calibrationWeight(const FxSmileTarget& target) const override;
        //! None: the closed-form fit is not the least-squares fit of the targets.
        Array fittedParams() const override { return {}; }
        //! The greeks the costs apply to: Black's by default, or slope greeks for the sticky-delta smile.
        virtual FxForwardGreeks costGreeks(const PlainVanillaPayoff& payoff,
                                           bool forwardPremium,
                                           Real notional,
                                           bool notionalInForeignCurrency) const;
    };

    /*! FX cost smile section with alpha = 0 (flat / constant-vol dynamics).

        The cost equation reduces to a quartic in total vol rho, whose
        smallest non-negative real root is taken, within smileRange; beyond
        it the total variance is linear.  Calibration is inherited from the
        base class using alpha = 0.
    */
    class FxCostSmileSectionFlatDynamics : public FxCostSmileSection {
      public:
        //! Date mode (see FxSmileSection).
        FxCostSmileSectionFlatDynamics(const Date& exerciseDate,
                                       const Handle<Quote>& spot,
                                       const ext::shared_ptr<FxSmileQuotes>& quotes,
                                       const Handle<YieldTermStructure>& foreignDiscount,
                                       const Handle<YieldTermStructure>& domesticDiscount,
                                       DeltaVolQuote::DeltaType deltaType,
                                       DeltaVolQuote::AtmType atmType,
                                       const DayCounter& dayCounter,
                                       const FxSettleConvention& settlement,
                                       const Date& referenceDate = Date(),
                                       bool weightedCalibrationFlag = true);

        //! Time mode (see FxSmileSection).
        FxCostSmileSectionFlatDynamics(Time exerciseTime,
                                       const Handle<Quote>& spot,
                                       const ext::shared_ptr<FxSmileQuotes>& quotes,
                                       const Handle<YieldTermStructure>& foreignDiscount,
                                       const Handle<YieldTermStructure>& domesticDiscount,
                                       DeltaVolQuote::DeltaType deltaType,
                                       DeltaVolQuote::AtmType atmType,
                                       const DayCounter& dayCounter = DayCounter(),
                                       bool weightedCalibrationFlag = true);

      private:
        //! \name FxSmileSectionByStrike interface
        //@{
        Volatility volByStrikeImpl(Real strike,
                                   Real fwd,
                                   Time tau,
                                   const std::vector<Real>& params) const override;
        //@}
    };

    /*! FX cost smile section with alpha = 1 (scaled / log-normal total-vol dynamics).

        The cost equation reduces to a quadratic in the total variance rho^2,
        solved analytically within smileRange; beyond it the total variance
        is linear.  Calibration is inherited from the base class using alpha = 1.
    */
    class FxCostSmileSectionScaledDynamics : public FxCostSmileSection {
      public:
        //! Date mode (see FxSmileSection).
        FxCostSmileSectionScaledDynamics(const Date& exerciseDate,
                                         const Handle<Quote>& spot,
                                         const ext::shared_ptr<FxSmileQuotes>& quotes,
                                         const Handle<YieldTermStructure>& foreignDiscount,
                                         const Handle<YieldTermStructure>& domesticDiscount,
                                         DeltaVolQuote::DeltaType deltaType,
                                         DeltaVolQuote::AtmType atmType,
                                         const DayCounter& dayCounter,
                                         const FxSettleConvention& settlement,
                                         const Date& referenceDate = Date(),
                                         bool weightedCalibrationFlag = true);

        //! Time mode (see FxSmileSection).
        FxCostSmileSectionScaledDynamics(Time exerciseTime,
                                         const Handle<Quote>& spot,
                                         const ext::shared_ptr<FxSmileQuotes>& quotes,
                                         const Handle<YieldTermStructure>& foreignDiscount,
                                         const Handle<YieldTermStructure>& domesticDiscount,
                                         DeltaVolQuote::DeltaType deltaType,
                                         DeltaVolQuote::AtmType atmType,
                                         const DayCounter& dayCounter = DayCounter(),
                                         bool weightedCalibrationFlag = true);

      private:
        //! \name FxSmileSectionByStrike interface
        //@{
        Volatility volByStrikeImpl(Real strike,
                                   Real fwd,
                                   Time tau,
                                   const std::vector<Real>& params) const override;
        //@}
    };

    //! Moments of the forward and vol moves implied by sticky-delta costs
    /*! With \f$ df = dF/F \f$ and \f$ \epsilon_s \f$ the change in total
        vol at a fixed delta, the costs are the moments
        \f$ C_\gamma = \langle df^2 \rangle \f$,
        \f$ C_\theta = \langle \epsilon_s \rangle \f$,
        \f$ C_\eta = \langle \epsilon_s df \rangle \f$,
        \f$ C_\omega = \langle \epsilon_s^2 \rangle \f$, with
        \f$ \langle df \rangle = 0 \f$ in pips and \f$ C_\gamma \f$ with
        premium adjustment (the drift in the foreign numeraire).
        \f$ \alpha \f$ is the regression slope of \f$ \epsilon_s \f$ on
        \f$ df \f$, and \f$ \epsilon_b = \epsilon_s - \alpha\, df \f$ the
        vol move uncorrelated with the forward, whose moments are kept.
    */
    struct FxStickyExpectedChanges {
        Real alpha;    //!< \f$ \mathrm{Cov}(\epsilon_s, df) / \mathrm{Var}(df) \f$
        Real dfBar;    //!< \f$ \langle df \rangle \f$
        Real df2Bar;   //!< \f$ \langle df^2 \rangle = C_\gamma \f$
        Real epsBar;   //!< \f$ \langle \epsilon_b \rangle \f$
        Real eps2Bar;  //!< \f$ \langle \epsilon_b^2 \rangle \f$

        Real dfVariance() const { return df2Bar - dfBar * dfBar; }
        Real epsVariance() const { return eps2Bar - epsBar * epsBar; }
        //! Whether the costs are moments of a real joint distribution of \f$ (df, \epsilon_s) \f$
        /*! i.e. their covariance matrix is positive semi-definite: as
            \f$ \epsilon_b \f$ is uncorrelated with \f$ df \f$, Var(df) > 0
            and Var(\f$ \epsilon_b \f$) \f$ \geq 0 \f$.
        */
        bool isAdmissible() const { return dfVariance() > 0.0 && epsVariance() >= 0.0; }

        //! Expected moves of the slope greeks, or of the Bartlett greeks if \c bartlettAdj.
        FxForwardChanges unconditional(bool bartlettAdj = false) const;
        //! Expected moves given the forward move \c df
        /*! Assumes \f$ \epsilon_b \f$ independent of \f$ df \f$ in mean
            and variance, not just uncorrelated with it.
        */
        FxForwardChanges conditional(Real df, bool bartlettAdj = false) const;
    };

    /*! FX cost smile section with flat (alpha = 0) total-vol dynamics and a
        sticky-delta smile.

        The smile moves with the forward: the change in total vol at a fixed
        strike is \f$ \Delta w = \Delta \tilde w - \beta \Delta F / F \f$
        with \f$ \beta = \partial w / \partial \ln K \f$ the local slope of
        the smile.  The cost equation then involves \f$ \beta \f$ and is an
        ODE for the smile, which FxStickyDeltaSmileSolver integrates from the
        strike where \f$ d_- = 0 \f$.

        Calibration starts from a linear (SVD) fit of the cost equation with
        slopes taken from finite differences of the quoted smile, then fits
        the cost ratios \f$ (C_\theta, C_\eta, C_\omega) / C_\gamma \f$ so
        that the ODE smile reprices the quotes, by Levenberg-Marquardt.  Like
        the other cost models it needs quotes that are points on the smile
        (delta-vol quotes or smile strangles).
    */
    class FxCostSmileSectionStickyDelta : public FxCostSmileSection {
      public:
        //! Date mode (see FxSmileSection).
        FxCostSmileSectionStickyDelta(const Date& exerciseDate,
                                      const Handle<Quote>& spot,
                                      const ext::shared_ptr<FxSmileQuotes>& quotes,
                                      const Handle<YieldTermStructure>& foreignDiscount,
                                      const Handle<YieldTermStructure>& domesticDiscount,
                                      DeltaVolQuote::DeltaType deltaType,
                                      DeltaVolQuote::AtmType atmType,
                                      const DayCounter& dayCounter,
                                      const FxSettleConvention& settlement,
                                      const Date& referenceDate = Date(),
                                      bool weightedCalibrationFlag = true);

        //! Time mode (see FxSmileSection).
        FxCostSmileSectionStickyDelta(Time exerciseTime,
                                      const Handle<Quote>& spot,
                                      const ext::shared_ptr<FxSmileQuotes>& quotes,
                                      const Handle<YieldTermStructure>& foreignDiscount,
                                      const Handle<YieldTermStructure>& domesticDiscount,
                                      DeltaVolQuote::DeltaType deltaType,
                                      DeltaVolQuote::AtmType atmType,
                                      const DayCounter& dayCounter = DayCounter(),
                                      bool weightedCalibrationFlag = true);

        //! Local slope \f$ \beta = \partial w / \partial \ln K \f$ of the total vol smile.
        Real slope(Rate strike) const;
        //! Convexity \f$ \kappa \f$ of the smile dynamics (see FxStickyDeltaSmile::convexity()).
        /*! Zero for these dynamics; see FxCostSmileSectionStickyDeltaConvex. */
        Real convexity(Rate strike) const;
        //! The sticky-delta move, \f$ -\beta \f$, plus the Bartlett \f$ \alpha \f$ of the costs
        /*! \c gammaCost is needed with premium-adjusted deltas (see expectedChanges()). */
        Real impliedVolForwardSensitivity(Rate strike, Real gammaCost) const override;
        //! convexity()
        Real impliedVolForwardConvexity(Rate strike) const override;
        //! Exact derivative of the vol with respect to strike, \f$ \beta / (K \sqrt{\tau}) \f$.
        Real volDerivative(Rate strike) const override;

        //! \name Greeks and expected changes (see FxForwardGreeks)
        /*! \c gammaCost scales the costs to a horizon (see costs(Real)). */
        //@{
        //! Slope greeks: Black's along the sticky-delta move of the smile
        /*! \f$ d\rho = -\beta\, df + \kappa\, df^2 \f$ at the strike, with
            the convexity \f$ \kappa \f$ of the dynamics (zero for this
            smile, see FxCostSmileSectionStickyDeltaConvex), which adds
            \f$ \kappa \Theta \f$ to gamma.
        */
        FxForwardGreeks fwdGreeks(const PlainVanillaPayoff& payoff,
                                  bool forwardPremium = true,
                                  Real notional = 1.0,
                                  bool notionalInForeignCurrency = true) const override;
        //! Slope greeks, or Bartlett greeks if \c bartlettAdj
        /*! The Bartlett greeks move the part of the vol change correlated
            with the forward, \f$ \alpha\, df \f$, into delta and gamma:
            \f$ \Delta + \alpha \Theta \f$, \f$ \Gamma + \alpha\, \mathrm{Vanna}
            + \alpha^2 \mathrm{Volga} \f$, \f$ \mathrm{Vanna} + 2 \alpha\,
            \mathrm{Volga} \f$.  With premium-adjusted deltas \f$ \alpha \f$
            depends on the scale of the costs, so \c gammaCost is then
            required.
        */
        FxForwardGreeks fwdGreeks(const PlainVanillaPayoff& payoff,
                                  bool forwardPremium,
                                  Real notional,
                                  bool notionalInForeignCurrency,
                                  bool bartlettAdj,
                                  Real gammaCost = Null<Real>()) const;
        //! Moments implied by the costs scaled to \c gammaCost.
        FxStickyExpectedChanges expectedChanges(Real gammaCost) const;
        //! Expected moves; with the matching greeks their expected P&L is zero.
        FxForwardChanges unconditionalChanges(Real gammaCost, bool bartlettAdj = false) const;
        //! Expected moves given the forward move \c df (see FxStickyExpectedChanges::conditional()).
        FxForwardChanges conditionalChanges(Real df, Real gammaCost, bool bartlettAdj = false) const;
        //@}

      protected:
        //! \name FxSmileSection interface
        /*! The parameters are the four costs
            \f$ [C_\gamma, C_\theta, C_\eta, C_\omega] \f$; since only their
            ratios matter, the fit fixes \f$ C_\gamma = 1 \f$ and searches
            \f$ (C_\theta, C_\eta, C_\omega) / C_\gamma \f$.
        */
        //@{
        Array initialParams() const override;
        void setParams(const Array& params) const override;
        //! The cost ratios \f$ (C_\theta, C_\eta, C_\omega) / C_\gamma \f$ the fit searches.
        Array fittedParams() const override;
        void setFittedParams(const Array& params) const override;
        //@}

        //! Smile for the given costs, solved over smileRange.
        virtual ext::shared_ptr<const FxStickyDeltaSolver>
        makeSolver(const std::vector<Real>& costs, Time tau) const;
        //! The slope greeks, to which the costs apply.
        FxForwardGreeks costGreeks(const PlainVanillaPayoff& payoff,
                                   bool forwardPremium,
                                   Real notional,
                                   bool notionalInForeignCurrency) const override;

      private:
        //! \name FxSmileSection interface
        //@{
        void calibrate() const override;
        //@}

        //! \name FxSmileSectionByStrike interface
        //@{
        Volatility volByStrikeImpl(Real strike,
                                   Real fwd,
                                   Time tau,
                                   const std::vector<Real>& params) const override;
        //@}

        // smile of the current params_, rebuilt by setParams()
        mutable ext::shared_ptr<const FxStickyDeltaSolver> solver_;
    };

    /*! FX cost smile section with flat (alpha = 0) total-vol dynamics, a
        sticky-delta smile and the convexity of exact sticky moneyness.

        As FxCostSmileSectionStickyDelta, except that the change in total
        vol at a fixed strike gains \f$ \kappa (\Delta F/F)^2 \f$ with
        \f$ \kappa = (\beta + w'')/2 \f$, given by the smile itself.  The
        cost equation is then a second-order boundary value problem, solved
        by FxStickyDeltaConvexSmileSolver; there is no extra parameter.
    */
    class FxCostSmileSectionStickyDeltaConvex : public FxCostSmileSectionStickyDelta {
      public:
        //! Date mode (see FxSmileSection).
        FxCostSmileSectionStickyDeltaConvex(const Date& exerciseDate,
                                            const Handle<Quote>& spot,
                                            const ext::shared_ptr<FxSmileQuotes>& quotes,
                                            const Handle<YieldTermStructure>& foreignDiscount,
                                            const Handle<YieldTermStructure>& domesticDiscount,
                                            DeltaVolQuote::DeltaType deltaType,
                                            DeltaVolQuote::AtmType atmType,
                                            const DayCounter& dayCounter,
                                            const FxSettleConvention& settlement,
                                            const Date& referenceDate = Date(),
                                            bool weightedCalibrationFlag = true);

        //! Time mode (see FxSmileSection).
        FxCostSmileSectionStickyDeltaConvex(Time exerciseTime,
                                            const Handle<Quote>& spot,
                                            const ext::shared_ptr<FxSmileQuotes>& quotes,
                                            const Handle<YieldTermStructure>& foreignDiscount,
                                            const Handle<YieldTermStructure>& domesticDiscount,
                                            DeltaVolQuote::DeltaType deltaType,
                                            DeltaVolQuote::AtmType atmType,
                                            const DayCounter& dayCounter = DayCounter(),
                                            bool weightedCalibrationFlag = true);

      protected:
        ext::shared_ptr<const FxStickyDeltaSolver>
        makeSolver(const std::vector<Real>& costs, Time tau) const override;
    };
} // namespace QuantLib

#endif
